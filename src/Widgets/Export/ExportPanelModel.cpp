#include "ExportPanelModel.h"

#include <Apps/AppManager.h>
#include <BECore/Application/CommandLine.h>
#include <BECore/Control/ControlService.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/MainWindow/IMainWindow.h>
#include <BECore/Utils/EngineVersion.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <EASTL/algorithm.h>
#include <Generated/ExportPanelModel.gen.hpp>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_misc.h>
#include <SDL3/SDL_platform_defines.h>
#include <Widgets/AssetBrowser/AssetReferences.h>
#include <Widgets/Console/EditorLauncher.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorSettings.h>
#include <Widgets/EditorLayout/EngineTools.h>
#include <Widgets/Export/Device/ExportDeviceRun.h>
#include <Widgets/Export/ExportAndroid.h>
#include <Widgets/Export/ExportApp.h>
#include <Widgets/Export/ExportScenes.h>
#include <Widgets/Export/ExportWeb.h>
#include <Widgets/Projects/Builds/BagiCi.h>

namespace BECore {

    namespace {

        constexpr StringView kLogName = "export.log";
        constexpr StringView kServeLogName = "export-serve.log";
        constexpr StringView kUploadLogName = "export-upload.log";
        constexpr StringView kDeviceLogName = "export-device.log";
        constexpr StringView kDeviceListLogName = "export-device-list.log";
        constexpr StringView kDeviceScreenshotName = "export-device.png";
        constexpr StringView kRunningDeviceText = "Running on the device";
        constexpr StringView kCancellingDeviceText = "Cancelling the run on the device";
        constexpr StringView kUploadChoiceName = "export.json";
        constexpr StringView kExportingProgressText = "Exporting";
        constexpr StringView kUploadingProgressText = "Uploading to builds";
        constexpr StringView kCancellingProgressText = "Cancelling the export";
        constexpr StringView kCancellingUploadText = "Cancelling the upload";
        constexpr StringView kWebSchemes[] = {"https://", "http://"};
        constexpr StringView kBlanks = " \t";
        constexpr StringView kStaleReason = "the project's files were saved after the package was made";
        constexpr StringView kStaleUploadText = "Not uploaded: the project's files were saved after the package was made. Export again, or send it anyway";

        /// A target the Export window can make. A new platform is one row, one field of the view and one check box of the asset
        struct ExportTargetKind {
            ExportPlatform platform;
            /// The name shown to a person; the desktop one is `desktopLabel` of the view
            StringView label;
            /// The folder below a named output folder when a run makes several
            StringView folder;
            bool ExportPanelView::* chosen;
            /// Null: always offered
            bool ExportPanelView::* offered;
        };

        constexpr ExportTargetKind kTargets[] = {
            {ExportPlatform::Desktop, "Desktop", "desktop", &ExportPanelView::desktop, nullptr},
            {ExportPlatform::Web, "Web", "web", &ExportPanelView::web, &ExportPanelView::offersWeb},
            {ExportPlatform::Android, "Android", "android", &ExportPanelView::android, &ExportPanelView::offersAndroid},
        };

#if defined(SDL_PLATFORM_MACOS)
        constexpr bool kDesktopIsMac = true;
#else
        constexpr bool kDesktopIsMac = false;
#endif

        const ExportTargetKind& KindOf(ExportPlatform platform) {
            return *eastl::find_if(eastl::begin(kTargets), eastl::end(kTargets), [platform](const ExportTargetKind& kind) { return kind.platform == platform; });
        }

        bool IsChosen(const ExportPanelView& view, const ExportTargetKind& kind) {
            return view.*kind.chosen && (kind.offered == nullptr || view.*kind.offered);
        }

        /// What the status of a run adds when packages of @p targets are on the builds page
        StringView SentText(const Vector<ExportTargetRun>& targets) {
            bool sent = false;
            bool already = false;
            for (const ExportTargetRun& target : targets) {
                sent = sent || target.upload == ExportUploadStatus::Sent;
                already = already || target.upload == ExportUploadStatus::Already;
            }
            return sent ? ". Uploaded to builds" : already ? ". Already in builds" : "";
        }

        std::expected<void, String> OpenWithSystem(StringView url) {
            const String text(url.data(), url.size());
            if (!SDL_OpenURL(text.c_str())) {
                return std::unexpected(String(SDL_GetError()));
            }
            return {};
        }

        void ReadRegisteredAppScenes(Vector<PoolString>& names) {
            for (const IntrusivePtr<IApp>& game : AppManager::GetInstance().GetAll()) {
                if (const PoolString scene = game->GetSceneName(); !scene.Empty()) {
                    names.push_back(scene);
                }
            }
        }

        /// The counts of @p check and what its rows do not show
        String SummaryOf(const ContentAssetCheck& check, size_t hidden) {
            String summary = Format("Missing: {}, unused: {}", check.missing.size(), check.unused.size());
            if (hidden > 0) {
                summary += Format(" ({} more not shown)", hidden);
            }
            if (!check.unchecked.empty()) {
                summary += ". Could not check: ";
                const size_t named = std::min(check.unchecked.size(), kMaxExportCheckNamedFiles);
                for (size_t i = 0; i < named; ++i) {
                    summary += Format("{}{}", i == 0 ? "" : ", ", check.unchecked[i]);
                }
                if (named < check.unchecked.size()) {
                    summary += Format(" and {} more", check.unchecked.size() - named);
                }
            }
            summary += ". Names built in code are not seen";
            return summary;
        }

        /// A new empty file at @p path. The old one is removed and not truncated: a cancelled export that is still ending writes on into its own
        std::expected<void, String> MakeEmptyLog(StringView path) {
            if (GetFileInfo(path)) {
                // A file that cannot be removed shows as the open that fails below
                static_cast<void>(RemoveFile(path));
            }
            if (const auto made = CreateDirectories(Path(path).Parent()); !made) {
                return made;
            }
            auto file = File::Open(path, FileMode::Write);
            if (!file) {
                return std::unexpected(std::move(file.error()));
            }
            return file->Close();
        }

        /// A pasted path often brings blanks along
        StringView Trimmed(StringView text) {
            const size_t first = text.find_first_not_of(kBlanks);
            if (first == StringView::npos) {
                return {};
            }
            return text.substr(first, text.find_last_not_of(kBlanks) - first + 1);
        }

    }  // namespace

    ExportPanelModel::ExportPanelModel() : _folderOpener(&OpenWithSystem), _gameScenes(&ReadRegisteredAppScenes) {
        SyncView();
    }

    void ExportPanelModel::Initialize() {
        _slots.Register();
        _progressSource = EditorProgressRegistry::GetInstance().Register([this] { return PollProgress(); });
        ControlService& service = _controlService != nullptr ? *_controlService : CoreManager::GetControlService();
        _jobHandle = service.Jobs().RegisterKind(kExportJobKind, _jobKind);
        _deviceControl.Register(service, _device);
    }

    TypedRef ExportPanelModel::GetObject() {
        return TypedRef::Of(_view);
    }

    void ExportPanelModel::Update() {
        if (_editorStale) {
            RefreshFromEditor();
        }
        PollExport();
        if (_listWanted) {
            _listWanted = false;
            // Only where the section shows, and silently without adb: the note says it
            if (_view.offersAndroid && GetExportAdb()) {
                ListDevices();
            }
        }
        if (_device.PollList()) {
            _viewStale = true;
        }
        if (_server) {
            if (const Optional<int> code = _server->Poll()) {
                _serveLog.Finish();
                FinishServer(*code);
            } else {
                _serveLog.Read();
            }
        }
        SyncView();
    }

    void ExportPanelModel::PollExport() {
        if (!_process) {
            return;
        }
        // Asked before the log is read: all a process wrote before it ended is in the file by now
        if (const Optional<int> code = _process->Poll()) {
            _log.Finish();
            Finish(*code);
        } else {
            _log.Read();
            if (_send.IsRunning()) {
                _send.ReadProgress(_log);
            }
        }
    }

    Optional<EditorProgress> ExportPanelModel::PollProgress() {
        PollExport();
        if (!_process) {
            return {};
        }
        if (_deviceRun) {
            return EditorProgress{_cancelRequested ? kCancellingDeviceText : kRunningDeviceText, {}};
        }
        if (_send.IsRunning()) {
            return EditorProgress{_cancelRequested ? kCancellingUploadText : kUploadingProgressText, _send.GetFraction()};
        }
        // The script's output has no reliable total, so there is no fraction
        return EditorProgress{_cancelRequested ? kCancellingProgressText : kExportingProgressText, {}};
    }

    void ExportPanelModel::OnOpenChanged(bool open) {
        if (open) {
            _editorStale = true;
            _listWanted = true;
        } else {
            _pointerOver = false;
        }
    }

    bool ExportPanelModel::RunCommand(StringView id, StringView argument) {
        const auto is = [id](PoolString command) { return id == command.ToStringView(); };
        if (is(EditorCommandIds::kExportStart)) {
            Start();
        } else if (is(EditorCommandIds::kExportCancel)) {
            Cancel();
        } else if (is(EditorCommandIds::kExportOpenFolder)) {
            OpenFolder(argument);
        } else if (is(EditorCommandIds::kExportRun)) {
            RunPackage(argument);
        } else if (is(EditorCommandIds::kExportStop)) {
            StopServer();
        } else if (is(EditorCommandIds::kExportCheck)) {
            CheckAssets();
        } else if (is(EditorCommandIds::kExportOpenPage)) {
            OpenPage();
        } else if (is(EditorCommandIds::kExportUpload)) {
            Upload(argument);
        } else if (is(EditorCommandIds::kExportUploadAnyway)) {
            UploadHeld();
        } else if (is(EditorCommandIds::kExportListDevices)) {
            ListDevices();
        } else if (is(EditorCommandIds::kExportRunOnDevice)) {
            RunOnDevice(argument);
        } else if (is(EditorCommandIds::kExportOpenScreenshot)) {
            OpenScreenshot();
        } else {
            return false;
        }
        SyncView();
        return true;
    }

    void ExportPanelModel::Start() {
        if (_process) {
            return;
        }
        // The new package replaces the folder a server may be reading
        StopServer();
        _cancelRequested = false;
        _runNoted = false;
        _view.resultFolder.clear();
        _view.pageUrl.clear();
        _uploadError.clear();
        _sendAlone = false;
        _deviceRun = false;
        Release();
        _log.Follow({});
        RefreshFromEditor();
        // Taken before the first process, so a save during the run counts
        _stamp = _view.offersUpload ? ReadExportInputStamp(Files().GetProjectFolder()) : ExportInputStamp{};
        // Chosen at the start: what runs is not changed by the box afterwards
        _sendWanted = _view.offersUpload && _view.upload;
        CheckAssets();
        _targets.clear();
        _current = 0;
        for (const ExportTargetKind& kind : kTargets) {
            if (IsChosen(_view, kind)) {
                _targets.push_back({.platform = kind.platform});
            }
        }
        if (_targets.empty()) {
            _reason = "tick a target to export";
            LOG_WARNING("Export: {}", _reason);
            SetState(ExportState::Failed);
            return;
        }
        const StringView output = Trimmed(_view.outputDirectory);
        _startedOutput.assign(output.data(), output.size());
        _startedConfig = _view.config;
        _startedInPackage = Package().has_value();
        SetState(ExportState::Running);
        LaunchNext();
    }

    void ExportPanelModel::LaunchNext() {
        const bool several = _targets.size() > 1;
        for (; _current < _targets.size(); ++_current) {
            ExportTargetRun& target = _targets[_current];
            if (several) {
                _log.Add(Format("== {} ({} of {})", LabelOf(target.platform), _current + 1, _targets.size()));
            }
            if (target.platform == ExportPlatform::Android) {
                if (auto app = ReadExportDeviceApp(Files().GetProjectFolder())) {
                    target.app = std::move(*app);
                } else {
                    target.appProblem = std::move(app.error());
                }
            }
            auto launched = Launch(target.platform);
            _viewStale = true;
            if (launched) {
                target.state = ExportTargetState::Running;
                return;
            }
            target.state = ExportTargetState::Failed;
            target.error = std::move(launched.error());
            LOG_WARNING("Export: {}", target.error);
            if (several) {
                _log.Add(Format("== export failed: {}", target.error));
            }
        }
        FinishTargets();
    }

    void ExportPanelModel::FinishTargets() {
        if (_sendWanted && !_cancelRequested) {
            if (Vector<size_t> targets = FindPackages({}); !targets.empty()) {
                if (IsStale()) {
                    _uploadError = String(kStaleReason);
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
        return ReadExportInputStamp(Files().GetProjectFolder()) != _stamp;
    }

    void ExportPanelModel::Hold(Vector<size_t> targets) {
        LOG_WARNING("Export: {}", kStaleUploadText);
        _held = std::move(targets);
        _view.uploadHeld = true;
        _view.staleUpload = String(kStaleUploadText);
        _viewStale = true;
    }

    void ExportPanelModel::Release() {
        _held.clear();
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
        if (_process || _held.empty() || !_view.offersUpload) {
            return;
        }
        Vector<size_t> targets = std::move(_held);
        Release();
        SendAlone(std::move(targets));
    }

    void ExportPanelModel::SendAlone(Vector<size_t> targets) {
        _cancelRequested = false;
        _runNoted = false;
        _sendAlone = true;
        _deviceRun = false;
        _sentNew = false;
        _uploadError.clear();
        _view.pageUrl.clear();
        // The job of a send has the send's lines only; the export's stay in its file
        _log.Follow({});
        SetState(ExportState::Running);
        if (!StartSend(std::move(targets))) {
            EndSendAlone();
        }
    }

    void ExportPanelModel::EndSendAlone() {
        _reason = _uploadError.empty() ? String() : Format("Upload failed: {}", _uploadError);
        SetState(_uploadError.empty() ? ExportState::Succeeded : _cancelRequested ? ExportState::Cancelled : ExportState::Failed);
    }

    bool ExportPanelModel::StartSend(Vector<size_t> targets) {
        Vector<String> folders;
        for (const size_t target : targets) {
            folders.push_back(_targets[target].folder);
        }
        _log.Add("== Uploading to builds");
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
            _uploadError = std::move(launched.error());
            LOG_WARNING("Export: could not upload: {}", _uploadError);
            for (const size_t target : targets) {
                _targets[target].upload = ExportUploadStatus::Failed;
                _targets[target].uploadError = _uploadError;
            }
            return false;
        }
        _send.Begin(std::move(targets), _log);
        return true;
    }

    void ExportPanelModel::FinishSend(int exitCode) {
        const ExportSendOutcome outcome = _send.ReadOutcome(exitCode, _process->GetReport(), _log);
        _process.reset();
        for (size_t i = 0; i < outcome.builds.size(); ++i) {
            ExportTargetRun& target = _targets[_send.GetTargets()[i]];
            target.upload = outcome.builds[i].status;
            target.uploadError = outcome.builds[i].error;
            _sentNew = _sentNew || outcome.builds[i].status == ExportUploadStatus::Sent;
        }
        _send.Clear();
        _uploadError = outcome.error;
        _view.pageUrl = outcome.page;
        if (!_uploadError.empty()) {
            LOG_WARNING("Export: upload failed: {}", _uploadError);
        }
        if (_sendAlone) {
            EndSendAlone();
        } else {
            EndRun();
        }
    }

    std::expected<void, String> ExportPanelModel::Launch(ExportPlatform platform) {
        const Path project = Files().GetProjectFolder();
        const Optional<Path>& package = Package();
        const String output = OutputOf(platform);
        if (!package) {
            return LaunchScript(project, platform, output);
        }
        if (project.Empty()) {
            return std::unexpected(String("Open a project first (File > Open project...)"));
        }
        return LaunchPackage(*package, project, platform, output);
    }

    String ExportPanelModel::OutputOf(ExportPlatform platform) const {
        if (_targets.size() < 2 || _startedOutput.empty()) {
            return _startedOutput;
        }
        return String((Path(_startedOutput) / KindOf(platform).folder).View());
    }

    StringView ExportPanelModel::LabelOf(ExportPlatform platform) const {
        return platform == ExportPlatform::Desktop ? StringView(_view.desktopLabel) : KindOf(platform).label;
    }

    std::expected<void, String> ExportPanelModel::LaunchScript(const Path& project, ExportPlatform platform, StringView output) {
        WarnOfProjectTool(Files(), kExportScript);
        const Optional<Path> script = FindProgramScript(Files(), kExportScript);
        if (!script) {
            return std::unexpected(Format("no {} under the content roots (a packaged build cannot export)", kExportScript));
        }
        _script = String(script->View());
        String executable;
        if (project.Empty()) {
            const CommandLine& commandLine = _commandLine != nullptr ? *_commandLine : CoreManager::GetCommandLine();
            auto resolved = ResolveExportExecutable(commandLine.GetProgramPath());
            if (!resolved) {
                return std::unexpected(std::move(resolved.error()));
            }
            executable = std::move(*resolved);
        }
        const auto logPath = StartLog();
        if (!logPath) {
            return std::unexpected(logPath.error());
        }

        Vector<String> excluded;
        if (project.Empty()) {
            for (const ExportSceneRow& scene : _view.scenes) {
                if (!scene.included) {
                    excluded.push_back(scene.name);
                }
            }
        }
        const ExportRequest request{
            .executable = executable, .project = project.View(), .config = _startedConfig, .platform = platform, .outputDirectory = output, .excludedScenes = {excluded.data(), excluded.size()}};
        const Vector<String> arguments = BuildExportLaunch(EnginePython(), _script, request);
        return Adopt(Launcher().Start({arguments.data(), arguments.size()}, *logPath));
    }

    std::expected<void, String> ExportPanelModel::LaunchPackage(const Path& package, const Path& project, ExportPlatform platform, StringView output) {
        const auto logPath = StartLog();
        if (!logPath) {
            return std::unexpected(logPath.error());
        }
        const ExportAppRequest request{.package = package, .project = project, .output = Path(output), .platform = platform};
        return Adopt(Launcher().StartPackageExport(request, *logPath));
    }

    std::expected<String, String> ExportPanelModel::StartLog() {
        auto logPath = ExportLogPath();
        if (!logPath) {
            return logPath;
        }
        return FollowNewLog(std::move(*logPath));
    }

    std::expected<String, String> ExportPanelModel::FollowNewLog(String path) {
        if (const auto emptied = MakeEmptyLog(path); !emptied) {
            return std::unexpected(emptied.error());
        }
        _log.FollowNext(path);
        return path;
    }

    std::expected<void, String> ExportPanelModel::Adopt(std::expected<UniquePtr<IExportProcess>, String> process) {
        if (!process) {
            return std::unexpected(std::move(process.error()));
        }
        _process = std::move(*process);
        if (!_runNoted) {
            _runNoted = true;
            _jobKind.NoteStarted();
        }
        return {};
    }

    void ExportPanelModel::Cancel() {
        if (!_process || _cancelRequested) {
            return;
        }
        _cancelRequested = true;
        _process->Cancel();
        _viewStale = true;
    }

    void ExportPanelModel::Finish(int exitCode) {
        if (_deviceRun) {
            FinishDeviceRun(exitCode);
            return;
        }
        if (_send.IsRunning()) {
            FinishSend(exitCode);
            return;
        }
        _process.reset();
        ExportTargetRun& target = _targets[_current];
        if (exitCode == 0) {
            target.state = ExportTargetState::Succeeded;
            target.folder.assign(_log.GetResultFolder().data(), _log.GetResultFolder().size());
            _listWanted = _listWanted || target.platform == ExportPlatform::Android;
        } else if (exitCode == kExportExitCancelled || _cancelRequested) {
            // A script that had to be killed has no exit code of its own
            target.state = ExportTargetState::Cancelled;
        } else {
            target.state = ExportTargetState::Failed;
            target.error = _log.GetFailure().empty() ? Format("the export ended with exit code {}", exitCode) : String(_log.GetFailure());
        }
        ++_current;
        if (target.state == ExportTargetState::Cancelled || (_cancelRequested && _current < _targets.size())) {
            for (; _current < _targets.size(); ++_current) {
                _targets[_current].state = ExportTargetState::Cancelled;
            }
            EndRun();
            return;
        }
        LaunchNext();
    }

    void ExportPanelModel::EndRun() {
        bool cancelled = false;
        bool failed = false;
        bool unsent = false;
        _reason.clear();
        for (const ExportTargetRun& target : _targets) {
            cancelled = cancelled || target.state == ExportTargetState::Cancelled;
            if (target.state == ExportTargetState::Failed) {
                failed = true;
                if (_targets.size() == 1) {
                    _reason = target.error;
                } else {
                    _reason += Format("{}{} failed: {}", _reason.empty() ? "" : ". ", LabelOf(target.platform), target.error);
                }
            }
            if (target.state == ExportTargetState::Succeeded && _view.resultFolder.empty()) {
                _view.resultFolder = target.folder;
            }
            unsent = unsent || (target.state == ExportTargetState::Succeeded && (!target.upload || *target.upload == ExportUploadStatus::Failed));
        }
        if (!_uploadError.empty()) {
            failed = true;
            _reason += Format("{}{}: {}", _reason.empty() ? "" : ". ", _held.empty() ? "Upload failed" : "Not uploaded", _uploadError);
        }
        // A cancel that came too late for every target still keeps the packages from being sent
        cancelled = cancelled || (_cancelRequested && _sendWanted && unsent);
        SetState(cancelled ? ExportState::Cancelled : failed ? ExportState::Failed : ExportState::Succeeded);
    }

    void ExportPanelModel::ListDevices() {
        const Optional<String>& adb = GetExportAdb();
        if (!adb) {
            ShowProblem(String(kExportNoAdbReason));
            return;
        }
        const auto log = BesideLog(kDeviceListLogName);
        const auto emptied = log ? MakeEmptyLog(*log) : std::expected<void, String>(std::unexpected(log.error()));
        if (!emptied) {
            ShowProblem(Format("Could not list the devices: {}", emptied.error()));
            return;
        }
        _device.StartList(Launcher(), *adb, *log);
        _viewStale = true;
    }

    std::expected<const ExportTargetRun*, String> ExportPanelModel::FindApk() const {
        for (const ExportTargetRun& target : _targets) {
            if (target.platform != ExportPlatform::Android || target.state != ExportTargetState::Succeeded || target.folder.empty()) {
                continue;
            }
            if (!target.app) {
                return std::unexpected(Format("The APK cannot be run: {}", target.appProblem));
            }
            return &target;
        }
        return std::unexpected(String("No APK yet: tick Android and export first"));
    }

    std::expected<String, String> ExportPanelModel::BesideLog(StringView name) const {
        const auto exportLog = ExportLogPath();
        if (!exportLog) {
            return std::unexpected(exportLog.error());
        }
        return String((Path(*exportLog).Parent() / name).View());
    }

    void ExportPanelModel::RunOnDevice(StringView serial) {
        if (_process) {
            return;
        }
        const Optional<String>& adb = GetExportAdb();
        if (!adb) {
            ShowProblem(String(kExportNoAdbReason));
            return;
        }
        const auto apk = FindApk();
        if (!apk) {
            ShowProblem(apk.error());
            return;
        }
        const ExportTargetRun& target = **apk;
        const auto logPath = BesideLog(kDeviceLogName);
        const auto screenshot = BesideLog(kDeviceScreenshotName);
        if (!logPath || !screenshot) {
            ShowProblem(Format("Not run: {}", logPath ? screenshot.error() : logPath.error()));
            return;
        }
        ExportDeviceRunRequest request;
        request.adb = *adb;
        request.serial.assign(serial.data(), serial.size());
        request.apk = String((Path(target.folder) / target.app->apk).View());
        request.package = target.app->package;
        request.screenshot = *screenshot;

        _cancelRequested = false;
        _runNoted = false;
        _sendAlone = false;
        _deviceRun = true;
        _device.BeginRun(request.screenshot);
        // The job of a run on a device has its lines only; the export's stay in its file
        _log.Follow({});
        SetState(ExportState::Running);
        const auto followed = FollowNewLog(*logPath);
        const auto launched = followed ? Adopt(Launcher().StartDeviceRun(request, *followed)) : std::expected<void, String>(std::unexpected(followed.error()));
        if (!launched) {
            _reason = Format("Run on device failed: {}", launched.error());
            LOG_WARNING("Export: {}", _reason);
            SetState(ExportState::Failed);
        }
    }

    void ExportPanelModel::FinishDeviceRun(int exitCode) {
        _device.EndRun(_process->GetReport());
        _process.reset();
        _reason.clear();
        if (exitCode == 0) {
            SetState(ExportState::Succeeded);
        } else if (exitCode == kExportExitCancelled) {
            SetState(ExportState::Cancelled);
        } else {
            const String why = !_device.GetError().empty() ? _device.GetError() : !_log.GetFailure().empty() ? String(_log.GetFailure()) : Format("it ended with exit code {}", exitCode);
            _reason = Format("Run on device failed: {}", why);
            SetState(ExportState::Failed);
        }
    }

    void ExportPanelModel::OpenScreenshot() {
        if (_device.GetScreenshot().empty()) {
            ShowProblem("There is no picture of a run on a device");
            return;
        }
        if (const auto opened = _folderOpener(FileUrlOf(_device.GetScreenshot())); !opened) {
            ShowProblem(Format("Could not open the picture: {}", opened.error()));
        } else {
            _viewStale = true;
        }
    }

    const ExportTargetRun* ExportPanelModel::FindResult(StringView platform, bool runnable) const {
        if (_state == ExportState::Running) {
            return nullptr;
        }
        for (const ExportTargetRun& target : _targets) {
            if (target.state != ExportTargetState::Succeeded || target.folder.empty() || (!platform.empty() && platform != EnumUtils<ExportPlatform>::ToString(target.platform))) {
                continue;
            }
            // A web page is served by one server at a time
            if (!runnable || (target.platform != ExportPlatform::Android && (target.platform != ExportPlatform::Web || !_server))) {
                return &target;
            }
        }
        return nullptr;
    }

    void ExportPanelModel::OpenPage() {
        if (!_view.offersPage) {
            return;
        }
        // The address is a tool's: the system would open a file or another program's scheme as well
        const StringView url = _view.pageUrl;
        if (eastl::none_of(eastl::begin(kWebSchemes), eastl::end(kWebSchemes), [url](StringView scheme) { return url.starts_with(scheme); })) {
            ShowProblem(Format("Not opened: '{}' is no web address", url));
        } else if (const auto opened = _folderOpener(url); !opened) {
            ShowProblem(Format("Could not open the page: {}", opened.error()));
        } else {
            _viewStale = true;
        }
    }

    StringView ExportPanelModel::UploadTool() const {
        if (_uploadTool) {
            return *_uploadTool;
        }
        const Optional<String>& tool = GetBagiCi();
        return tool ? StringView(*tool) : StringView();
    }

    void ExportPanelModel::OpenFolder(StringView platform) {
        const ExportTargetRun* target = FindResult(platform, false);
        if (target == nullptr) {
            if (_view.hasResult) {
                ShowProblem(Format("No {} package to open", platform));
            }
            return;
        }
        if (const auto opened = _folderOpener(FileUrlOf(target->folder)); !opened) {
            ShowProblem(Format("Could not open the folder: {}", opened.error()));
        } else {
            _viewStale = true;
        }
    }

    void ExportPanelModel::RunPackage(StringView platform) {
        const ExportTargetRun* target = FindResult(platform, true);
        if (target == nullptr) {
            return;
        }
        if (target->platform == ExportPlatform::Web) {
            Serve(target->folder);
            return;
        }
        Vector<String> arguments;
        if (_startedInPackage) {
            auto launch = BuildExportedAppRunLaunch(target->folder);
            if (!launch) {
                ShowProblem(Format("Could not run the app: {}", launch.error()));
                return;
            }
            arguments = std::move(*launch);
        } else {
            arguments = BuildPackageRunLaunch(EnginePython(), _script, target->folder);
        }
        if (const auto started = Launcher().StartDetached({arguments.data(), arguments.size()}); !started) {
            ShowProblem(Format("Could not run the app: {}", started.error()));
        } else {
            _viewStale = true;
        }
    }

    void ExportPanelModel::Serve(const String& folder) {
        if (_server) {
            return;
        }
        const auto exportLog = ExportLogPath();
        if (!exportLog) {
            ShowProblem(Format("Could not serve the page: {}", exportLog.error()));
            return;
        }
        const String logPath((Path(*exportLog).Parent() / kServeLogName).View());
        if (const auto emptied = MakeEmptyLog(logPath); !emptied) {
            ShowProblem(Format("Could not serve the page: {}", emptied.error()));
            return;
        }
        _serveLog.Follow(logPath);
        auto server = StartServer(folder, logPath);
        if (!server) {
            ShowProblem(Format("Could not serve the page: {}", server.error()));
            return;
        }
        _server = std::move(*server);
        _stopRequested = false;
        _viewStale = true;
        if (_startedInPackage) {
            OpenServedPage();
        }
    }

    std::expected<UniquePtr<IExportProcess>, String> ExportPanelModel::StartServer(const String& folder, const String& log) {
        if (_startedInPackage) {
            return Launcher().StartPageServer(folder, log);
        }
        const Vector<String> arguments = BuildPackageServeLaunch(EnginePython(), _script, folder);
        return Launcher().Start({arguments.data(), arguments.size()}, log);
    }

    void ExportPanelModel::OpenServedPage() {
        // The line is in the log once the start returned
        _serveLog.Read();
        const StringView url = _serveLog.GetServeUrl();
        const IntrusivePtr<IMainWindow>& window = CoreManager::GetMainWindow();
        // Nobody would see the browser of an unattended run, which reads the address from `serveUrl`
        if (url.empty() || (window && window->IsUnattended())) {
            return;
        }
        if (const auto opened = _folderOpener(url); !opened) {
            ShowProblem(Format("Could not open the page: {}", opened.error()));
        }
    }

    void ExportPanelModel::StopServer() {
        if (!_server || _stopRequested) {
            return;
        }
        _stopRequested = true;
        // The process is kept and polled until it ends: only `Poll` kills one that does not
        _server->Cancel();
    }

    void ExportPanelModel::FinishServer(int exitCode) {
        _server.reset();
        if (_stopRequested) {
            _stopRequested = false;
            return;
        }
        const StringView failure = _serveLog.GetFailure();
        ShowProblem(failure.empty() ? Format("The server ended with exit code {}", exitCode) : Format("The server stopped: {}", failure));
    }

    void ExportPanelModel::SetState(ExportState state) {
        _state = state;
        _viewStale = true;
    }

    void ExportPanelModel::ShowProblem(String problem) {
        // What is already due is made first, so the next SyncView does not write over the problem
        SyncView();
        LOG_WARNING("Export: {}", problem);
        _view.status = std::move(problem);
        _view.statusStyle = PanelTextStyle::Error;
    }

    void ExportPanelModel::SyncView() {
        const bool outputMoved = _log.GetRevision() != _shownRevision;
        if (outputMoved && (_log.GetErrorCount() != _view.errorCount || _log.GetWarningCount() != _view.warningCount)) {
            _view.errorCount = _log.GetErrorCount();
            _view.warningCount = _log.GetWarningCount();
            _viewStale = true;
        }
        _shownRevision = _log.GetRevision();
        // The box is written by its control, which tells the model nothing
        if (_uploadChoiceRead) {
            _uploadChoice.Store(_view.upload);
        }
        // The boxes are written by the controls, which tell the model nothing
        _view.canStart = _state != ExportState::Running && eastl::any_of(eastl::begin(kTargets), eastl::end(kTargets), [this](const ExportTargetKind& kind) { return IsChosen(_view, kind); });
        if (!_viewStale) {
            SyncServerView();
            return;
        }
        _viewStale = false;
        _view.countsText = Format("Errors: {}, warnings: {}", _view.errorCount, _view.warningCount);
        _view.running = _state == ExportState::Running;
        _view.canCancel = _view.running && !_cancelRequested;
        _view.hasResult = !_view.running && !_view.resultFolder.empty();
        _view.offersPage = !_view.running && !_view.pageUrl.empty();
        SyncSceneRows();
        SyncStatus();
        SyncResultRows();
        SyncDeviceView();
        SyncServerView();
    }

    void ExportPanelModel::SyncStatus() {
        const bool several = _targets.size() > 1;
        switch (_state) {
            case ExportState::Running:
                if (_cancelRequested) {
                    _view.status = "Cancelling...";
                } else if (_deviceRun) {
                    _view.status = "Running on the device...";
                } else if (_send.IsRunning()) {
                    _view.status = "Uploading to builds...";
                } else if (several && _current < _targets.size()) {
                    _view.status = Format("Exporting {} ({} of {})...", LabelOf(_targets[_current].platform), _current + 1, _targets.size());
                } else {
                    _view.status = "Exporting...";
                }
                _view.statusStyle = PanelTextStyle::Normal;
                break;
            case ExportState::Succeeded:
                if (_deviceRun) {
                    _view.status = Format("Ran on {}", _device.GetModel().empty() ? String("the device") : _device.GetModel());
                } else if (_sendAlone) {
                    _view.status = _sentNew ? "Uploaded to builds" : "Already in builds";
                } else if (several) {
                    _view.status = Format("All {} exports succeeded{}", _targets.size(), SentText(_targets));
                } else if (_targets.front().platform == ExportPlatform::Android && !_targets.front().upload) {
                    _view.status = "Export succeeded. Run it on a device below, or copy the .apk to the phone and open it there";
                } else {
                    _view.status = Format("Export succeeded{}", SentText(_targets));
                }
                _view.statusStyle = PanelTextStyle::Success;
                break;
            case ExportState::Failed:
                if (_deviceRun || _sendAlone) {
                    _view.status = _reason;
                } else if (several) {
                    const auto succeeded = eastl::count_if(_targets.begin(), _targets.end(), [](const ExportTargetRun& target) { return target.state == ExportTargetState::Succeeded; });
                    _view.status = Format("{} of {} exports succeeded. {}{}", succeeded, _targets.size(), _reason, _uploadError.empty() ? SentText(_targets) : StringView());
                } else if (!_uploadError.empty()) {
                    _view.status = Format("Export succeeded. {}", _reason);
                } else {
                    _view.status = Format("Export failed: {}", _reason);
                }
                _view.statusStyle = PanelTextStyle::Error;
                break;
            case ExportState::Cancelled:
                if (_deviceRun) {
                    _view.status = "Run on device cancelled";
                } else {
                    _view.status = eastl::any_of(_targets.begin(), _targets.end(), [](const ExportTargetRun& target) { return target.upload.has_value(); }) ? "Upload cancelled" : "Export cancelled";
                }
                _view.statusStyle = PanelTextStyle::Warning;
                break;
            default:
                _view.status = "Nothing is exported yet";
                _view.statusStyle = PanelTextStyle::Disabled;
                break;
        }
    }

    void ExportPanelModel::SyncResultRows() {
        _view.severalTargets = _targets.size() > 1;
        _view.results.resize(_view.severalTargets ? _targets.size() : 0);
        for (size_t i = 0; i < _view.results.size(); ++i) {
            const ExportTargetRun& target = _targets[i];
            ExportResultRow& row = _view.results[i];
            const StringView platform = EnumUtils<ExportPlatform>::ToString(target.platform);
            const StringView label = LabelOf(target.platform);
            row.platform.assign(platform.data(), platform.size());
            row.label.assign(label.data(), label.size());
            row.folder = target.folder;
            row.canOpen = _state != ExportState::Running && target.state == ExportTargetState::Succeeded && !target.folder.empty();
            switch (target.state) {
                case ExportTargetState::Waiting:
                    row.status = "Waiting";
                    row.style = PanelTextStyle::Disabled;
                    break;
                case ExportTargetState::Running:
                    row.status = "Exporting...";
                    row.style = PanelTextStyle::Normal;
                    break;
                case ExportTargetState::Succeeded:
                    row.style = PanelTextStyle::Success;
                    if (_send.Holds(i)) {
                        row.status = "Uploading...";
                        row.style = PanelTextStyle::Normal;
                    } else if (!target.upload) {
                        row.status = "Succeeded";
                    } else if (*target.upload == ExportUploadStatus::Failed) {
                        row.status = Format("Not sent: {}", target.uploadError);
                        row.style = PanelTextStyle::Error;
                    } else {
                        row.status = *target.upload == ExportUploadStatus::Sent ? "Sent" : "Already there";
                    }
                    break;
                case ExportTargetState::Failed:
                    row.status = Format("Failed: {}", target.error);
                    row.style = PanelTextStyle::Error;
                    break;
                case ExportTargetState::Cancelled:
                    row.status = "Cancelled";
                    row.style = PanelTextStyle::Warning;
                    break;
            }
        }
    }

    void ExportPanelModel::SyncDeviceView() {
        if (!_view.offersAndroid) {
            return;
        }
        const bool hasAdb = GetExportAdb().has_value();
        const auto apk = FindApk();
        const bool idle = _state != ExportState::Running;
        const Vector<ExportAdbDevice>& devices = _device.GetDevices();
        _view.devices.resize(devices.size());
        bool ready = false;
        for (size_t i = 0; i < devices.size(); ++i) {
            const ExportAdbDevice& device = devices[i];
            ExportDeviceRow& row = _view.devices[i];
            row.serial = device.serial;
            row.model = device.model;
            const bool usable = device.state == ExportAdbState::Device;
            ready = ready || usable;
            const StringView advice = ExportAdbStateAdvice(device.state);
            row.state = advice.empty() ? String(ExportAdbStateWord(device.state)) : Format("{}: {}", ExportAdbStateWord(device.state), advice);
            row.canRun = usable && idle && apk.has_value() && hasAdb;
        }
        _view.hasDevices = !devices.empty();
        _view.canRefreshDevices = hasAdb && !_device.IsListing();
        String note;
        if (!hasAdb) {
            note = kExportNoAdbReason;
        } else if (_device.IsListing()) {
            note = "Looking for devices...";
        } else if (!_device.GetListProblem().empty()) {
            note = _device.GetListProblem();
        } else if (!apk) {
            note = apk.error();
        } else if (!_device.IsListed()) {
            note = "Press Refresh to look for devices";
        } else if (!ready) {
            note = "No device is ready: the State column says what to do";
        }
        _view.deviceNote = std::move(note);
        _view.hasDeviceNote = !_view.deviceNote.empty();
        _view.deviceSummary = _device.GetSummary();
        _view.hasDeviceSummary = !_view.deviceSummary.empty();
        // A run that is going has removed the picture of the one before
        _view.hasDeviceScreenshot = idle && !_device.GetScreenshot().empty();
    }

    void ExportPanelModel::SyncServerView() {
        _view.serving = _server != nullptr;
        _view.canStop = _view.serving && !_stopRequested;
        _view.offersRun = _view.hasResult && eastl::any_of(_targets.begin(), _targets.end(),
                                                           [](const ExportTargetRun& target) { return target.state == ExportTargetState::Succeeded && target.platform != ExportPlatform::Android; });
        _view.canRun = _view.offersRun && FindResult({}, true) != nullptr;
        _view.offersOpenFolder = _view.hasResult && !_view.severalTargets;
        _view.offersSingleRun = _view.offersRun && !_view.severalTargets;
        _view.offersSend = _view.offersUpload && _view.hasResult;
        // The rows follow the server too: a web page cannot be run twice
        for (size_t i = 0; i < _view.results.size(); ++i) {
            const ExportTargetRun& target = _targets[i];
            _view.results[i].canUpload = _view.offersUpload && _view.results[i].canOpen;
            _view.results[i].canRun = _view.results[i].canOpen && target.platform != ExportPlatform::Android && (target.platform != ExportPlatform::Web || !_view.serving);
        }
        const StringView url = _view.serving ? _serveLog.GetServeUrl() : StringView{};
        if (StringView(_view.serveUrl) != url) {
            _view.serveUrl.assign(url.data(), url.size());
        }
    }

    std::expected<String, String> ExportPanelModel::ExportLogPath() const {
        if (!_logPath.empty()) {
            return _logPath;
        }
        const Path userDirectory = EditorUserDirectory();
        if (userDirectory.View().empty()) {
            return std::unexpected(String("there is no editor user folder to write the log to"));
        }
        return String((userDirectory / kLogName).View());
    }

    void ExportPanelModel::RefreshFromEditor() {
        _editorStale = false;
        // Once: from then on the box is the person's and the file follows it
        if (!_uploadChoiceRead) {
            if (const auto logPath = ExportLogPath()) {
                _view.upload = _uploadChoice.Load(Path(*logPath).Parent() / kUploadChoiceName);
                _uploadChoiceRead = true;
            }
        }
        RefreshOffers();
        RefreshUnsaved();
        RefreshScenes();
        _viewStale = true;
    }

    void ExportPanelModel::RefreshOffers() {
        const Optional<Path>& package = Package();
        const bool packaged = package.has_value();
        const bool project = !Files().GetProjectFolder().Empty();
        // The package's page is tried on its own server, so a build without the sockets offers none
        _view.offersWeb = !packaged || (BE_WITH_REMOTE_CONTROL && FindExportWebPlayer(*package).has_value());
        _view.offersAndroid = project && (!packaged || FindExportAndroidPlayer(*package).has_value());
        _view.offersPlatform = _view.offersWeb || _view.offersAndroid;
        _view.offersScenes = !packaged && !project;
        _view.offersConfig = !packaged;
        _view.offersUpload = project && !UploadTool().empty();
        _view.desktopLabel = packaged || (project && kDesktopIsMac) ? "Mac app" : "Desktop";
        // With no other target there is no box to tick
        _view.desktop = _view.desktop || !_view.offersPlatform;
    }

    void ExportPanelModel::RefreshUnsaved() {
        const EditorDocuments& documents = _documents != nullptr ? *_documents : CoreManager::GetEditorDocuments();
        _view.hasUnsaved = false;
        for (const EditorDocumentState& document : documents.Collect()) {
            _view.hasUnsaved = _view.hasUnsaved || document.dirty;
        }
    }

    void ExportPanelModel::RefreshScenes() {
        // A list that could not be read has no rows to take the choice from
        if (!_view.scenes.empty()) {
            _excluded.clear();
            for (const ExportSceneRow& row : _view.scenes) {
                if (!row.included) {
                    _excluded.push_back(row.name);
                }
            }
        }
        _view.scenes.clear();
        const Vector<Path> layers = Files().GetMountLayers(MountPoints::config);
        auto names = ReadExportScenes({layers.data(), layers.size()});
        _view.scenesUnread = !names;
        if (!names) {
            _view.scenesProblem = Format("The scenes cannot be listed ({}): every scene is exported", names.error());
            return;
        }
        Vector<PoolString> asked;
        _gameScenes(asked);
        for (String& name : *names) {
            const bool first = _view.scenes.empty();
            const bool isAsked = eastl::any_of(asked.begin(), asked.end(), [&name](PoolString scene) { return scene.ToStringView() == StringView(name); });
            ExportSceneRow& row = _view.scenes.emplace_back();
            row.locked = first || isAsked;
            row.included = row.locked || eastl::find(_excluded.begin(), _excluded.end(), name) == _excluded.end();
            if (first) {
                row.tooltip = "The app opens on the first scene, so it is always exported";
            } else if (isAsked) {
                row.tooltip = "The app asks for this scene, so it is always exported";
            }
            row.name = std::move(name);
        }
        SyncSceneRows();
    }

    void ExportPanelModel::SyncSceneRows() {
        for (ExportSceneRow& row : _view.scenes) {
            row.editable = !row.locked && _state != ExportState::Running;
        }
    }

    void ExportPanelModel::CheckAssets() {
        ContentAssetCheck check = CheckContentAssets(Files());
        const size_t total = check.missing.size() + check.unused.size();
        const size_t shown = std::min(total, kMaxExportCheckRows);
        _view.findings.clear();
        _view.findings.reserve(shown);
        for (const MissingAsset& missing : check.missing) {
            if (_view.findings.size() == shown) {
                break;
            }
            ExportCheckRow& row = _view.findings.emplace_back();
            row.problem = "Missing";
            row.path = missing.name;
            row.where = Format("{}:{}", missing.use.file, missing.use.line);
            row.style = PanelTextStyle::Error;
        }
        for (const String& unused : check.unused) {
            if (_view.findings.size() == shown) {
                break;
            }
            ExportCheckRow& row = _view.findings.emplace_back();
            row.problem = "Unused";
            row.path = unused;
            row.style = PanelTextStyle::Warning;
        }
        _view.checked = true;
        _view.hasFindings = !_view.findings.empty();
        _view.checkSummary = SummaryOf(check, total - shown);
    }

    const FileSystem& ExportPanelModel::Files() const {
        return _fileSystem != nullptr ? *_fileSystem : CoreManager::GetFileSystem();
    }

    const Optional<Path>& ExportPanelModel::Package() const {
        return _package ? _package : GetExportPackage();
    }

    IExportLauncher& ExportPanelModel::Launcher() {
        if (_launcher != nullptr) {
            return *_launcher;
        }
        if (!_ownLauncher) {
            _ownLauncher = MakeExportLauncher();
        }
        return *_ownLauncher;
    }

}  // namespace BECore
