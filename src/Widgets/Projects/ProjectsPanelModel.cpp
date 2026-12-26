#include "ProjectsPanelModel.h"

#include <BECore/Config/ContentVersion.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/MainWindow/IMainWindow.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/Utils/ToolProcess.h>
#include <Generated/ProjectsPanelModel.gen.hpp>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorHost.h>
#include <Widgets/EditorLayout/EditorSettings.h>
#include <Widgets/Projects/Builds/BagiCi.h>
#include <Widgets/Projects/ProjectFolders.h>

namespace BECore {

    namespace {

        constexpr StringView kOpenMark = "open now";
        constexpr StringView kHereMark = "on this computer";
        constexpr StringView kNewerMark = "update the editor";
        constexpr StringView kNoProgramLine = "This computer has no bagi-ci, so the projects sent to builds are not listed";
        constexpr StringView kReadingLine = "Reading the builds...";
        constexpr StringView kNoBuildsLine = "No project was sent to builds yet";
        /// The program's progress and end are looked for this often: a line of progress does not wake the loop
        constexpr std::chrono::milliseconds kPollPeriod{200};
        /// Of `YYYY-MM-DDTHH:MM`, which starts the time a build names
        constexpr size_t kMinuteLength = 16;
        constexpr size_t kDateLength = 10;
        constexpr float kPercent = 100.0f;

        String ToMinute(StringView madeAt) {
            String text(madeAt.substr(0, kMinuteLength));
            if (text.size() > kDateLength && text[kDateLength] == 'T') {
                text[kDateLength] = ' ';
            }
            return text;
        }

        String OnOneLine(StringView text) {
            String line(text);
            std::replace_if(line.begin(), line.end(), [](char symbol) { return symbol == '\n' || symbol == '\r' || symbol == '\t'; }, ' ');
            return line;
        }

        /// Over the models of a run: a switch of the run mode makes a new one, which does not bring the dialog back
        bool& StartOffered() {
            static bool offered = false;
            return offered;
        }

        StringView WithoutTrailingSlash(StringView path) {
            while (path.size() > 1 && path.ends_with('/')) {
                path.remove_suffix(1);
            }
            return path;
        }

    }  // namespace

    ProjectsPanelModel::ProjectsPanelModel() : _launcher(&StartDetachedProgram), _listRunner(MakeBagiCiRunner()) {}

    TypedRef ProjectsPanelModel::GetObject() {
        return TypedRef::Of(_view);
    }

    void ProjectsPanelModel::ResetStartForTests() {
        StartOffered() = false;
    }

    void ProjectsPanelModel::Update() {
        if (!_started) {
            _started = true;
            Start();
        }
        PollBuilds();
        PollFetch();
        if (_listRunner->IsRunning() || (_fetch && _fetch->IsRunning())) {
            CoreManager::GetFrameDemand().WakeAt(std::chrono::steady_clock::now() + kPollPeriod);
        }
    }

    bool ProjectsPanelModel::RunCommand(StringView id, StringView argument) {
        const auto is = [id](PoolString command) { return id == command.ToStringView(); };
        if (is(EditorCommandIds::kProjectLists) || (is(EditorCommandIds::kProjectOpen) && argument.empty())) {
            Open();
        } else if (is(EditorCommandIds::kProjectListsClose) || is(EditorCommandIds::kProjectListsFolder)) {
            _view.open = false;
            // Nobody waits for the list any more, but a fetch may; a download goes on
            if (!_waiting) {
                DropBuilds();
            }
        } else if (is(EditorCommandIds::kProjectListsOpenLocal)) {
            OpenLocal(argument);
        } else if (is(EditorCommandIds::kProjectListsOpenBuild)) {
            if (_view.open) {
                Fetch(argument, true);
            }
        } else if (is(EditorCommandIds::kProjectFetch)) {
            Fetch(argument, false);
        } else if (is(EditorCommandIds::kProjectListsRefresh)) {
            ReadBuilds();
        } else if (is(EditorCommandIds::kProjectListsCancel)) {
            Cancel();
        } else {
            return false;
        }
        return true;
    }

    void ProjectsPanelModel::Start() {
        const Path& project = Files().GetProjectFolder();
        if (!project.Empty()) {
            if (const auto recorded = Library().RecordOpened(project); !recorded) {
                LOG_WARNING("Projects: '{}' is not kept in the list: {}", project.View(), recorded.error());
            }
        }
        if (StartOffered()) {
            return;
        }
        StartOffered() = true;
        if (project.Empty() && !IsUnattended() && IsEditorCommandAvailable(PoolString(EditorCommandIds::kProjectLists).ToStringView())) {
            Open();
        }
    }

    void ProjectsPanelModel::Open() {
        _view.error.clear();
        _view.hasError = false;
        _view.open = true;
        ListLocal();
        ReadBuilds();
    }

    void ProjectsPanelModel::ListLocal() {
        const StringView open = WithoutTrailingSlash(Files().GetProjectFolder().View());
        _view.local.clear();
        for (const LibraryProject& project : Library().List()) {
            LocalProjectRow& row = _view.local.emplace_back();
            row.name = project.name;
            row.folder = String(project.folder.View());
            if (!open.empty() && WithoutTrailingSlash(project.folder.View()) == open) {
                row.mark = String(kOpenMark);
                row.style = PanelTextStyle::Success;
                row.canOpen = false;
            }
        }
        _view.noLocal = _view.local.empty();
    }

    void ProjectsPanelModel::OpenLocal(StringView folder) {
        if (!_view.open || folder.empty()) {
            return;
        }
        _view.error.clear();
        _view.hasError = false;
        OpenInProgram(folder);
    }

    void ProjectsPanelModel::OpenInProgram(StringView folder) {
        if (const auto opens = CheckProjectOpens(Files(), Path(folder)); !opens) {
            ShowError(opens.error());
        } else if (const auto opened = OpenInNewProgram(folder, _commandLine != nullptr ? *_commandLine : CoreManager::GetCommandLine(), Files(), _launcher); !opened) {
            ShowError(Format("'{}' could not be opened: {}", folder, opened.error()));
        } else {
            _view.open = false;
        }
    }

    void ProjectsPanelModel::ReadBuilds() {
        if (_listRunner->IsRunning()) {
            return;
        }
        const Optional<String>& program = GetBagiCi();
        if (!program) {
            SetBuildsLine(String(kNoProgramLine));
        } else if (const auto started = _listRunner->Start(BuildBagiCiList(*program)); !started) {
            SetBuildsLine(Format("The builds cannot be listed: {}", started.error()));
        } else {
            SetBuildsLine(String(kReadingLine));
        }
    }

    void ProjectsPanelModel::PollBuilds() {
        const Optional<BagiCiAnswer> answer = _listRunner->Poll();
        if (!answer) {
            return;
        }
        if (_listDropped) {
            _listDropped = false;
            SetBuildsLine({});
            // Asked for again while the cancel was on its way
            if (_view.open || _waiting) {
                ReadBuilds();
            }
            return;
        }
        const Optional<String> waiting = std::move(_waiting);
        _waiting.reset();
        const auto list = ReadBagiCiList(*answer);
        if (!list) {
            _builds.clear();
            ShowBuilds();
            SetBuildsLine(Format("The builds cannot be listed: {}", list.error()));
            if (waiting) {
                _view.busy = false;
                SetStatus(_view.buildsLine);
            }
            return;
        }
        _builds = LatestBuilds(list->builds);
        ShowBuilds();
        SetBuildsLine(String(_builds.empty() ? kNoBuildsLine : StringView()));
        if (waiting) {
            _view.busy = false;
            _opens = _waitingOpens;
            StartFetch(*waiting);
        }
    }

    void ProjectsPanelModel::DropBuilds() {
        if (_listRunner->IsRunning()) {
            _listDropped = true;
            _listRunner->Cancel();
        }
    }

    void ProjectsPanelModel::ShowBuilds() {
        _view.builds.clear();
        for (const BagiCiBuild& build : _builds) {
            BuildProjectRow& row = _view.builds.emplace_back();
            row.project = build.project;
            row.madeAt = ToMinute(build.madeAt);
            row.machine = OnOneLine(build.machine);
            row.note = OnOneLine(build.note);
            row.engineVersion = OnOneLine(build.engineVersion);
        }
        MarkBuilds();
        _view.hasBuilds = !_view.builds.empty();
    }

    void ProjectsPanelModel::MarkBuilds() {
        for (size_t index = 0; index < _view.builds.size() && index < _builds.size(); ++index) {
            const BagiCiBuild& build = _builds[index];
            BuildProjectRow& row = _view.builds[index];
            if (Library().FindBuild(build.id)) {
                row.mark = String(kHereMark);
                row.style = PanelTextStyle::Success;
            } else if (build.contentVersion && *build.contentVersion > kContentVersion) {
                row.mark = String(kNewerMark);
                row.style = PanelTextStyle::Warning;
            } else {
                row.mark.clear();
                row.style = PanelTextStyle::Normal;
            }
        }
    }

    void ProjectsPanelModel::Fetch(StringView project, bool opens) {
        if (project.empty()) {
            return;
        }
        _view.error.clear();
        _view.hasError = false;
        if (_view.busy) {
            ShowError(String("Another project is downloading"));
            return;
        }
        _view.ready.clear();
        _view.hasReady = false;
        _opens = opens;
        const bool known = std::any_of(_builds.begin(), _builds.end(), [project](const BagiCiBuild& build) { return StringView(build.project) == project; });
        if (!known) {
            // The list is older than the request, or was never read
            ReadBuilds();
        }
        // While a list is read, the kept one may name a version that a newer one replaced
        if (_listRunner->IsRunning()) {
            _waiting = String(project);
            _waitingOpens = opens;
            _view.busy = true;
            _view.progress = 0.0f;
            SetStatus(String(kReadingLine));
        } else if (known) {
            StartFetch(project);
        } else {
            SetStatus(_view.buildsLine);
        }
    }

    void ProjectsPanelModel::StartFetch(StringView project) {
        const auto build = std::find_if(_builds.begin(), _builds.end(), [project](const BagiCiBuild& kept) { return StringView(kept.project) == project; });
        if (build == _builds.end()) {
            SetStatus(Format("No project '{}' was sent to builds", project));
            return;
        }
        const auto started = Fetcher().Start(GetBagiCi(), *build);
        if (!started) {
            SetStatus(started.error());
        } else if (*started) {
            FinishFetch(**started);
        } else {
            _fetching = String(project);
            _shownPercent = -1;
            _view.busy = true;
            _view.progress = 0.0f;
            PollFetch();
        }
    }

    void ProjectsPanelModel::PollFetch() {
        if (!_fetch || !_view.busy || _waiting) {
            return;
        }
        if (const auto fetched = _fetch->Poll()) {
            _view.busy = false;
            FinishFetch(*fetched);
            return;
        }
        _view.progress = _fetch->GetProgress();
        const int percent = static_cast<int>(_view.progress * kPercent);
        if (percent != _shownPercent) {
            _shownPercent = percent;
            SetStatus(Format("Downloading '{}': {}%", _fetching, percent));
        }
    }

    void ProjectsPanelModel::FinishFetch(const std::expected<Path, String>& fetched) {
        if (!fetched) {
            SetStatus(fetched.error());
            return;
        }
        _view.ready = String(fetched->View());
        _view.hasReady = true;
        SetStatus(Format("The project is in '{}'", fetched->View()));
        if (_view.open) {
            ListLocal();
        }
        MarkBuilds();
        if (_opens) {
            OpenInProgram(_view.ready);
        }
    }

    void ProjectsPanelModel::Cancel() {
        if (_waiting) {
            _waiting.reset();
            _view.busy = false;
            DropBuilds();
            SetStatus(String("The download was cancelled"));
        } else if (_fetch) {
            _fetch->Cancel();
        }
    }

    ProjectFetch& ProjectsPanelModel::Fetcher() {
        if (!_fetch) {
            _fetch = MakeUnique<ProjectFetch>(_fetchRunner ? std::move(_fetchRunner) : MakeBagiCiRunner(), Library());
        }
        return *_fetch;
    }

    void ProjectsPanelModel::SetBuildsLine(String line) {
        _view.buildsLine = std::move(line);
        _view.hasBuildsLine = !_view.buildsLine.empty();
    }

    void ProjectsPanelModel::SetStatus(String status) {
        _view.status = std::move(status);
        _view.hasStatus = !_view.status.empty();
    }

    ProjectLibrary& ProjectsPanelModel::Library() {
        if (!_library) {
            // With no window there is no editor of a person, so their own folder is left alone
            const bool windowed = CoreManager::IsInstanceCreated() && CoreManager::GetMainWindow();
            _library = ProjectLibrary(windowed ? EditorUserDirectory() : Path(), DocumentsProjectsFolder());
        }
        return *_library;
    }

    bool ProjectsPanelModel::IsUnattended() const {
        if (_unattended) {
            return *_unattended;
        }
        const IntrusivePtr<IMainWindow>& window = CoreManager::GetMainWindow();
        return !window || window->IsUnattended();
    }

    const FileSystem& ProjectsPanelModel::Files() const {
        return _fileSystem != nullptr ? *_fileSystem : CoreManager::GetFileSystem();
    }

    void ProjectsPanelModel::ShowError(String error) {
        _view.error = std::move(error);
        _view.hasError = true;
    }

}  // namespace BECore
