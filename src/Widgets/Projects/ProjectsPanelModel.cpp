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
#include <Widgets/Projects/Builds/BagiCi.h>
#include <Widgets/Projects/ProjectFolders.h>

namespace BECore {

    namespace {

        constexpr StringView kOpenMark = "open now";
        constexpr StringView kHereMark = "on this computer";
        constexpr StringView kChangedThereMark = "on this computer, changed there";
        constexpr StringView kNewerThanYoursMark = "newer than yours";
        constexpr StringView kBothChangedMark = "changed here and in builds";
        constexpr StringView kSameMark = "same as in builds";
        constexpr StringView kNewerInBuildsMark = "newer in builds";
        constexpr StringView kChangedHereMark = "changed here";
        constexpr StringView kCheckingMark = "checking";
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

        /// What a row of this computer says about its side; nothing where nothing is known
        StringView SideMark(ProjectSide side, bool listed) {
            switch (side) {
                case ProjectSide::Same:
                    // With no build to compare with, "same" would claim what nobody knows
                    return listed ? kSameMark : StringView();
                case ProjectSide::NewerInBuilds:
                    return kNewerInBuildsMark;
                case ProjectSide::EditedHere:
                    return kChangedHereMark;
                case ProjectSide::BothChanged:
                    return kBothChangedMark;
                case ProjectSide::Unknown:
                    break;
            }
            return {};
        }

        /// Over the models of a run: a switch of the run mode makes a new one, which does not bring the dialog back
        bool& StartOffered() {
            static bool offered = false;
            return offered;
        }

    }  // namespace

    ProjectsPanelModel::ProjectsPanelModel() : _launcher(&StartDetachedProgram), _listRunner(MakeBagiCiRunner()) {}

    ProjectsPanelModel::~ProjectsPanelModel() {
        if (_retry.IsPending()) {
            Record(UserFileRetry::Clock::now());
        }
    }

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
        RetryRecord();
        PollBuilds();
        PollFetch();
        PollCheck();
        if (_listRunner->IsRunning() || (_fetch && _fetch->IsRunning()) || (_check && _check->IsRunning())) {
            CoreManager::GetFrameDemand().WakeAt(std::chrono::steady_clock::now() + kPollPeriod);
        }
    }

    bool ProjectsPanelModel::RunCommand(StringView id, StringView argument) {
        const auto is = [id](PoolString command) { return id == command.ToStringView(); };
        if (is(EditorCommandIds::kProjectLists) || (is(EditorCommandIds::kProjectOpen) && argument.empty())) {
            Open();
        } else if (is(EditorCommandIds::kProjectListsClose) || is(EditorCommandIds::kProjectListsFolder)) {
            CloseDialog();
        } else if (is(EditorCommandIds::kProjectSend)) {
            // The dialog of the send takes its place; that one's model runs the command too
            CloseDialog();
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

    void ProjectsPanelModel::CloseDialog() {
        _view.open = false;
        DropCheck();
        // Nobody waits for the list any more, but a fetch may; a download goes on
        if (!_waiting) {
            DropBuilds();
        }
    }

    void ProjectsPanelModel::Start() {
        const Path& project = Files().GetProjectFolder();
        if (!project.Empty()) {
            _openProject = project;
            Record(UserFileRetry::Clock::now());
        }
        if (StartOffered()) {
            return;
        }
        StartOffered() = true;
        if (project.Empty() && !IsUnattended() && IsEditorCommandAvailable(PoolString(EditorCommandIds::kProjectLists).ToStringView())) {
            Open();
        }
    }

    void ProjectsPanelModel::RetryRecord(UserFileRetry::Clock::time_point now) {
        if (_retry.IsDue(now)) {
            Record(now);
        }
        _retry.Update();
    }

    void ProjectsPanelModel::Record(UserFileRetry::Clock::time_point now) {
        const auto recorded = Library().RecordOpened(_openProject);
        if (recorded) {
            _retry.Succeed();
            return;
        }
        if (!_retry.IsPending()) {
            LOG_WARNING("Projects: '{}' is not kept in the list: {}", _openProject.View(), recorded.error());
        }
        // An editor with no list to keep would be tried for ever
        if (Library().KeepsList()) {
            _retry.Fail(kProjectLibraryFile, now);
        }
    }

    void ProjectsPanelModel::Open() {
        _view.error.clear();
        _view.hasError = false;
        _view.open = true;
        ReadLocal();
        CheckLocal();
        ShowSides();
        ReadBuilds();
    }

    void ProjectsPanelModel::ReadLocal() {
        Vector<LocalProject> read;
        String unread;
        for (LibraryProject& project : Library().List(&unread)) {
            LocalProject& entry = read.emplace_back();
            entry.project = std::move(project);
            const Optional<ProjectBuildRecord>& record = entry.project.record;
            const auto kept = std::find_if(_local.begin(), _local.end(), [&entry](const LocalProject& old) { return old.project.folder == entry.project.folder; });
            if (record && kept != _local.end() && kept->project.record && kept->project.record->files == record->files && kept->project.record->stamp == record->stamp) {
                entry.edits = kept->edits;
                entry.checking = kept->checking;
            }
        }
        _local = std::move(read);
        if (!unread.empty()) {
            ShowError(std::move(unread));
        }
    }

    void ProjectsPanelModel::CheckLocal() {
        Vector<FingerprintTarget> targets;
        for (LocalProject& local : _local) {
            // A record with no fingerprint has nothing to compare the files with
            local.checking = local.project.record && !local.project.record->files.empty();
            if (local.checking) {
                targets.push_back({local.project.folder, local.project.record->stamp});
            }
        }
        if (!_check) {
            _check = MakeUnique<ProjectFingerprintJob>(_fingerprintThread);
        }
        _check->Start(std::move(targets));
    }

    void ProjectsPanelModel::PollCheck() {
        if (!_check) {
            return;
        }
        const Optional<Vector<ProjectFingerprint>> read = _check->Poll();
        if (!read) {
            return;
        }
        for (const ProjectFingerprint& result : *read) {
            const auto local = std::find_if(_local.begin(), _local.end(), [&result](const LocalProject& entry) { return entry.project.folder == result.folder; });
            if (local == _local.end() || !local->checking) {
                continue;
            }
            local->checking = false;
            if (!result.error.empty()) {
                local->edits = ProjectEdits::Unknown;
            } else {
                local->edits = result.unchanged || result.files.fingerprint == local->project.record->files ? ProjectEdits::Unchanged : ProjectEdits::Edited;
            }
        }
        ShowSides();
    }

    void ProjectsPanelModel::DropCheck() {
        if (_check) {
            _check->Cancel();
        }
        for (LocalProject& local : _local) {
            local.checking = false;
        }
    }

    void ProjectsPanelModel::ShowSides() {
        ShowLocal();
        MarkBuilds();
    }

    void ProjectsPanelModel::ShowLocal() {
        const Path open = ComparableFolder(Files().GetProjectFolder());
        const bool hasProgram = GetBagiCi().has_value();
        _view.local.clear();
        for (const LocalProject& local : _local) {
            const LibraryProject& project = local.project;
            LocalProjectRow& row = _view.local.emplace_back();
            row.name = project.name;
            row.folder = String(project.folder.View());
            row.project = project.record ? project.record->project : String();
            const BagiCiBuild* latest = project.record ? FindLatest(project.record->project) : nullptr;
            const ProjectSide side = CompareProjectSides(project.record, local.edits, latest);
            const StringView mark = local.checking ? kCheckingMark : SideMark(side, latest != nullptr);
            if (project.folder == open) {
                row.mark = String(kOpenMark);
                row.style = PanelTextStyle::Success;
                row.canOpen = false;
            }
            if (!mark.empty()) {
                row.mark += Format("{}{}", row.mark.empty() ? "" : ", ", mark);
            }
            if (side == ProjectSide::NewerInBuilds || side == ProjectSide::BothChanged) {
                row.style = PanelTextStyle::Warning;
            }
            row.canGetNewer = hasProgram && side == ProjectSide::NewerInBuilds;
            row.canSend = hasProgram && side != ProjectSide::Same;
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
            DropCheck();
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
            if (_waiting && !_listRunner->IsRunning()) {
                _waiting.reset();
                _view.busy = false;
                SetStatus(_view.buildsLine);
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
        ReadLocal();
        ShowSides();
        _view.hasBuilds = !_view.builds.empty();
    }

    void ProjectsPanelModel::MarkBuilds() {
        for (size_t index = 0; index < _view.builds.size() && index < _builds.size(); ++index) {
            const BagiCiBuild& build = _builds[index];
            BuildProjectRow& row = _view.builds[index];
            bool here = false;
            bool hereEdited = false;
            bool older = false;
            bool olderEdited = false;
            for (const LocalProject& local : _local) {
                const Optional<ProjectBuildRecord>& record = local.project.record;
                if (!record) {
                    continue;
                }
                const bool edited = local.edits == ProjectEdits::Edited;
                if (record->build == build.id) {
                    here = true;
                    hereEdited = hereEdited || edited;
                } else if (record->project == build.project && IsNewerBuild(*record, build)) {
                    older = true;
                    olderEdited = olderEdited || edited;
                }
            }
            if (here) {
                row.mark = String(hereEdited ? kChangedThereMark : kHereMark);
                row.style = PanelTextStyle::Success;
            } else if (build.contentVersion && *build.contentVersion > kContentVersion) {
                row.mark = String(kNewerMark);
                row.style = PanelTextStyle::Warning;
            } else if (older) {
                row.mark = String(olderEdited ? kBothChangedMark : kNewerThanYoursMark);
                row.style = PanelTextStyle::Warning;
            } else {
                row.mark.clear();
                row.style = PanelTextStyle::Normal;
            }
        }
    }

    const BagiCiBuild* ProjectsPanelModel::FindLatest(StringView project) const {
        const auto found = std::find_if(_builds.begin(), _builds.end(), [project](const BagiCiBuild& build) { return StringView(build.project) == project; });
        return found != _builds.end() ? &*found : nullptr;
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
        ReadLocal();
        if (_view.open) {
            CheckLocal();
        }
        ShowSides();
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
            _fetch = MakeUnique<ProjectFetch>(_fetchRunner ? std::move(_fetchRunner) : MakeBagiCiRunner(), Library(), _fingerprintThread);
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
            _library = MakeEditorProjectLibrary();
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
