// The send of the Export window's packages to the person's artifacts (Upload/CLAUDE.md)

#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/Utils/EngineVersion.h>
#include <Widgets/Export/ExportPanelModel.h>
#include <Widgets/Export/Upload/ExportUpload.h>

namespace BECore {

    namespace {

        constexpr StringView kUploadLogName = "export-upload.log";
        constexpr StringView kStaleReason = "the project's files were saved after the package was made";
        constexpr StringView kStaleUploadText = "Not uploaded: the project's files were saved after the package was made. Export again, or send it anyway";

    }  // namespace

    void ExportPanelModel::FinishTargets() {
        if (_upload.IsWanted() && !_cancelRequested) {
            if (Vector<size_t> targets = FindPackages({}); !targets.empty()) {
                if (IsStale()) {
                    _upload.SetError(String(kStaleReason));
                    Hold(std::move(targets));
                } else if (StartSend(std::move(targets))) {
                    return;
                }
            }
        }
        EndRun();
    }

    Vector<size_t> ExportPanelModel::FindPackages(StringView platform) const {
        Vector<size_t> found;
        for (size_t i = 0; i < _targets.size(); ++i) {
            const ExportTargetRun& target = _targets[i];
            if (target.state == ExportTargetState::Succeeded && !target.folder.empty() && (platform.empty() || platform == EnumUtils<ExportPlatform>::ToString(target.platform))) {
                found.push_back(i);
            }
        }
        return found;
    }

    bool ExportPanelModel::IsStale() const {
        return _upload.IsStale(Files().GetProjectFolder());
    }

    void ExportPanelModel::Hold(Vector<size_t> targets) {
        LOG_WARNING("Export: {}", kStaleUploadText);
        _upload.Hold(std::move(targets));
        _view.uploadHeld = true;
        _view.staleUpload = String(kStaleUploadText);
        _viewStale = true;
    }

    void ExportPanelModel::Release() {
        _upload.Release();
        _view.uploadHeld = false;
        _view.staleUpload.clear();
        _viewStale = true;
    }

    void ExportPanelModel::Upload(StringView platform) {
        if (_process) {
            return;
        }
        RefreshOffers();
        if (!_view.offersUpload) {
            ShowProblem("Not uploaded: it takes bagi-ci on this computer and an open project");
            return;
        }
        Vector<size_t> targets = FindPackages(platform);
        if (targets.empty()) {
            ShowProblem(Format("No {}{}package to upload", platform, platform.empty() ? "" : " "));
            return;
        }
        Release();
        if (IsStale()) {
            Hold(std::move(targets));
        } else {
            SendAlone(std::move(targets));
        }
    }

    void ExportPanelModel::UploadHeld() {
        RefreshOffers();
        if (_process || !_upload.HasHeld() || !_view.offersUpload) {
            return;
        }
        Vector<size_t> targets = _upload.TakeHeld();
        Release();
        SendAlone(std::move(targets));
    }

    void ExportPanelModel::SendAlone(Vector<size_t> targets) {
        _cancelRequested = false;
        _runNoted = false;
        _upload.BeginAlone();
        _deviceRun = false;
        _view.pageUrl.clear();
        // The job of a send has the send's lines only; the export's stay in its file
        _log.Follow({});
        SetState(ExportState::Running);
        if (!StartSend(std::move(targets))) {
            EndSendAlone();
        }
    }

    void ExportPanelModel::EndSendAlone() {
        const String& error = _upload.GetError();
        _reason = error.empty() ? String() : Format("Upload failed: {}", error);
        SetState(error.empty() ? ExportState::Succeeded : _cancelRequested ? ExportState::Cancelled : ExportState::Failed);
    }

    bool ExportPanelModel::StartSend(Vector<size_t> targets) {
        Vector<String> folders;
        for (const size_t target : targets) {
            folders.push_back(_targets[target].folder);
        }
        _log.Add("== Uploading to artifacts");
        auto logPath = ExportLogPath();
        if (logPath) {
            logPath = FollowNewLog(String((Path(*logPath).Parent() / kUploadLogName).View()));
        }
        // Without a name the tool finds one of its own, or says why it cannot
        const auto manifest = ReadProjectManifest(Files().GetProjectFolder());
        const StringView name = manifest ? StringView(manifest->_name) : StringView();
        const Vector<String> arguments = BuildExportUploadLaunch(UploadTool(), name, kEngineVersion, {folders.data(), folders.size()});
        auto launched = logPath ? Adopt(Launcher().StartUpload({arguments.data(), arguments.size()}, *logPath)) : std::expected<void, String>(std::unexpected(logPath.error()));
        _viewStale = true;
        if (!launched) {
            _upload.SetError(std::move(launched.error()));
            LOG_WARNING("Export: could not upload: {}", _upload.GetError());
            for (const size_t target : targets) {
                _targets[target].upload = ExportUploadStatus::Failed;
                _targets[target].uploadError = _upload.GetError();
            }
            return false;
        }
        _upload.Send().Begin(std::move(targets), _log);
        return true;
    }

    void ExportPanelModel::FinishSend(int exitCode) {
        const ExportSendOutcome outcome = _upload.ReadOutcome(exitCode, _process->GetReport(), _log);
        _process.reset();
        for (size_t i = 0; i < outcome.builds.size(); ++i) {
            ExportTargetRun& target = _targets[_upload.Send().GetTargets()[i]];
            target.upload = outcome.builds[i].status;
            target.uploadError = outcome.builds[i].error;
        }
        _upload.Send().Clear();
        _view.pageUrl = outcome.page;
        if (!_upload.GetError().empty()) {
            LOG_WARNING("Export: upload failed: {}", _upload.GetError());
        }
        if (_upload.IsAlone()) {
            EndSendAlone();
        } else {
            EndRun();
        }
    }

}  // namespace BECore
