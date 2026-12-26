#include "SendProjectPanelModel.h"

#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <Generated/SendProjectPanelModel.gen.hpp>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/PageLeaveGuard.h>
#include <Widgets/Projects/ProjectFolders.h>
#include <Widgets/Projects/ProjectSides.h>

namespace BECore {

    namespace {

        /// The program's progress and end are looked for this often: a line of progress does not wake the loop
        constexpr std::chrono::milliseconds kPollPeriod{200};
        constexpr float kPercent = 100.0f;

        Vector<String> EditorUnsavedIds() {
            return GetUnsavedEditIds(CoreManager::GetEditorDocuments(), CoreManager::GetSceneEditHistory().IsDirty());
        }

        String NameOfProject(const Path& folder) {
            const auto manifest = ReadProjectManifest(folder);
            return manifest ? manifest->_name : String(PathFilename(folder.View()));
        }

    }  // namespace

    SendProjectPanelModel::SendProjectPanelModel() : _listRunner(MakeBagiCiRunner()), _unsaved(&EditorUnsavedIds) {}

    TypedRef SendProjectPanelModel::GetObject() {
        return TypedRef::Of(_view);
    }

    void SendProjectPanelModel::Update() {
        PollBuilds();
        PollSend();
        if (_listRunner->IsRunning() || (_send && _send->IsRunning())) {
            CoreManager::GetFrameDemand().WakeAt(std::chrono::steady_clock::now() + kPollPeriod);
        }
    }

    bool SendProjectPanelModel::RunCommand(StringView id, StringView argument) {
        const auto is = [id](PoolString command) { return id == command.ToStringView(); };
        if (is(EditorCommandIds::kProjectSend)) {
            Open(argument);
        } else if (is(EditorCommandIds::kProjectSendStart)) {
            Start();
        } else if (is(EditorCommandIds::kProjectSendCancel)) {
            if (_send) {
                _send->Cancel();
            }
        } else if (is(EditorCommandIds::kProjectSendClose)) {
            _view.open = false;
        } else {
            return false;
        }
        return true;
    }

    void SendProjectPanelModel::Open(StringView folder) {
        _view.open = true;
        if (_view.busy) {
            return;
        }
        const Path target = ComparableFolder(folder.empty() ? Files().GetProjectFolder() : Path(folder));
        if (!_unseen || target != _folder) {
            SetStatus({});
            SetSent({});
            _view.note.clear();
        }
        _unseen = false;
        Show(target);
        if (const Optional<String>& program = GetBagiCi(); program && _view.hasProject && !_listRunner->IsRunning()) {
            // A list that does not start or fails only leaves the dialog without its warning
            if (const auto started = _listRunner->Start(BuildBagiCiList(*program)); !started) {
                LOG_WARNING("Projects: the builds cannot be listed: {}", started.error());
            }
        }
    }

    void SendProjectPanelModel::Show(const Path& folder) {
        _folder = folder;
        _view.hasProject = !folder.Empty();
        _view.noProject = !_view.hasProject;
        _view.canSend = _view.hasProject;
        _view.name = _view.hasProject ? NameOfProject(folder) : String();
        _view.folder = String(folder.View());
        _view.unsaved.clear();
        if (_view.hasProject && folder == ComparableFolder(Files().GetProjectFolder())) {
            const Vector<String> ids = _unsaved();
            for (const String& document : ids) {
                _view.unsaved += Format("{}{}", _view.unsaved.empty() ? "Not saved: " : ", ", document);
            }
            if (!ids.empty()) {
                _view.unsaved += ". Only the saved files are sent: close this, save and open it again to include them.";
            }
        }
        _view.hasUnsaved = !_view.unsaved.empty();
        _builds.clear();
        SetWarning({});
    }

    void SendProjectPanelModel::Start() {
        if (!_view.open || !_view.hasProject || _view.busy) {
            return;
        }
        SetSent({});
        const auto started = Sender().Start(GetBagiCi(), _folder, _view.note);
        if (!started) {
            SetStatus(started.error());
            return;
        }
        _view.busy = true;
        _view.canSend = false;
        _view.progress = 0.0f;
        _shownPercent = -1;
        PollSend();
    }

    void SendProjectPanelModel::PollSend() {
        if (!_view.busy) {
            return;
        }
        const auto ended = _send->Poll();
        if (!ended) {
            const BagiCiProgress progress = _send->GetProgress();
            _view.progress = progress.fraction;
            const int percent = static_cast<int>(progress.fraction * kPercent);
            if (percent != _shownPercent || progress.packing != _packing) {
                _shownPercent = percent;
                _packing = progress.packing;
                SetStatus(Format("{} '{}': {}%", _packing ? "Packing" : "Sending", _view.name, percent));
            }
            return;
        }
        _view.busy = false;
        _view.canSend = true;
        _unseen = !_view.open;
        if (!*ended) {
            SetStatus(ended->error());
            return;
        }
        const BagiCiSent& sent = **ended;
        SetStatus({});
        SetWarning({});
        _builds.clear();
        SetSent(Format("{} #{} of '{}'", sent.already ? "The builds already hold these files as" : "Sent as", sent.build.id, sent.build.project));
    }

    void SendProjectPanelModel::PollBuilds() {
        const Optional<BagiCiAnswer> answer = _listRunner->Poll();
        if (!answer) {
            return;
        }
        const auto list = ReadBagiCiList(*answer);
        if (!list) {
            LOG_WARNING("Projects: the builds cannot be listed: {}", list.error());
            return;
        }
        _builds = LatestBuilds(list->builds);
        ShowWarning();
    }

    void SendProjectPanelModel::ShowWarning() {
        if (!_view.hasProject || _view.hasSent) {
            return;
        }
        const Optional<ProjectBuildRecord> record = ReadProjectBuildRecord(_folder);
        const StringView project = record ? StringView(record->project) : StringView(_view.name);
        const auto latest = std::find_if(_builds.begin(), _builds.end(), [project](const BagiCiBuild& build) { return StringView(build.project) == project; });
        if (latest == _builds.end() || (record && !IsNewerBuild(*record, *latest))) {
            return;
        }
        SetWarning(Format("The builds hold {} of '{}', sent from '{}' at {}. Sending makes yours the latest; nothing is merged.",
                          record ? "a newer version" : "a version this folder is not known to come from", project, latest->machine, latest->madeAt));
    }

    void SendProjectPanelModel::SetStatus(String status) {
        _view.status = std::move(status);
        _view.hasStatus = !_view.status.empty();
    }

    void SendProjectPanelModel::SetSent(String sent) {
        _view.sent = std::move(sent);
        _view.hasSent = !_view.sent.empty();
    }

    void SendProjectPanelModel::SetWarning(String warning) {
        _view.warning = std::move(warning);
        _view.hasWarning = !_view.warning.empty();
    }

    ProjectSend& SendProjectPanelModel::Sender() {
        if (!_send) {
            _send = MakeUnique<ProjectSend>(_sendRunner ? std::move(_sendRunner) : MakeBagiCiRunner(), Library(), _fingerprintThread);
        }
        return *_send;
    }

    ProjectLibrary& SendProjectPanelModel::Library() {
        if (!_library) {
            _library = MakeEditorProjectLibrary();
        }
        return *_library;
    }

    const FileSystem& SendProjectPanelModel::Files() const {
        return _fileSystem != nullptr ? *_fileSystem : CoreManager::GetFileSystem();
    }

}  // namespace BECore
