#pragma once

#include <BECore/Control/ControlJobs.h>
#include <BECore/File/Path.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <BECore/Widgets/PanelAssets/PanelElements.h>
#include <Widgets/Export/Device/ExportDevice.h>
#include <Widgets/Export/Device/ExportDeviceControl.h>
#include <Widgets/Export/ExportJobKind.h>
#include <Widgets/Export/ExportLaunch.h>
#include <Widgets/Export/ExportLog.h>
#include <Widgets/Export/ExportSlots.h>
#include <Widgets/Export/Upload/ExportInputStamp.h>
#include <Widgets/Export/Upload/ExportSend.h>
#include <Widgets/Export/Upload/ExportUploadChoice.h>
#include <Widgets/Feedback/EditorProgress.h>
#include <Widgets/PanelAssets/IPanelModel.h>
#include <cstdint>
#include <expected>

namespace BECore {

    class CommandLine;
    class ControlService;
    class EditorDocuments;
    class FileSystem;

    CORE_ENUM(ExportState, uint8_t, Idle, Running, Succeeded, Failed, Cancelled)

    CORE_ENUM(ExportTargetState, uint8_t, Waiting, Running, Succeeded, Failed, Cancelled)

    /// One target of a run, in the order the run makes them
    struct ExportTargetRun {
        ExportPlatform platform = ExportPlatform::Desktop;
        ExportTargetState state = ExportTargetState::Waiting;
        /// Where the package is, once it succeeded
        String folder;
        /// Why it failed
        String error;
        /// What became of its package on the way to the builds; nothing while it was not sent there
        Optional<ExportUploadStatus> upload;
        /// Why it was not sent
        String uploadError;
        /// What a run on a device needs of an APK, read when the target started
        Optional<ExportDeviceApp> app;
        /// Why `app` could not be read
        String appProblem;
    };

    /// The lines of a server's output the model keeps: it needs the address and the reason of an end
    inline constexpr size_t kMaxExportServeLogLines = 100;

    /// The rows of findings the panel lists at most; the summary counts the others
    inline constexpr size_t kMaxExportCheckRows = 200;

    /// The files a check could not read that its summary names; it counts the others
    inline constexpr size_t kMaxExportCheckNamedFiles = 5;

    /// A scene of the game, as the list of the panel shows it
    struct ExportSceneRow {
        BE_CLASS(ExportSceneRow)

        BE_REFLECT_FIELD String name;
        BE_REFLECT_FIELD bool included = true;
        /// The game opens on it or asks for it by name, so it cannot be left out
        BE_REFLECT_FIELD bool locked = false;
        /// The choice can be changed now: not locked and no export runs
        BE_REFLECT_FIELD bool editable = true;
        /// Why a locked scene cannot be left out; empty otherwise
        BE_REFLECT_FIELD String tooltip;
    };

    /// A finding of the check of the assets
    struct ExportCheckRow {
        BE_CLASS(ExportCheckRow)

        BE_REFLECT_FIELD String problem;
        BE_REFLECT_FIELD String path;
        /// The file and the line that name a missing asset; empty for an unused file
        BE_REFLECT_FIELD String where;
        BE_REFLECT_FIELD PanelTextStyle style = PanelTextStyle::Normal;
    };

    /// A target of a run of several, as the table of results shows it
    struct ExportResultRow {
        BE_CLASS(ExportResultRow)

        /// The name of the `ExportPlatform`: what `export.run`, `export.openFolder` and `export.upload` take as their argument
        BE_REFLECT_FIELD String platform;
        BE_REFLECT_FIELD String label;
        BE_REFLECT_FIELD String status;
        BE_REFLECT_FIELD PanelTextStyle style = PanelTextStyle::Normal;
        BE_REFLECT_FIELD String folder;
        BE_REFLECT_FIELD bool canOpen = false;
        BE_REFLECT_FIELD bool canRun = false;
        BE_REFLECT_FIELD bool canUpload = false;
    };

    /**
     * @brief What the Export window's asset binds to
     *
     * `desktop`, `web`, `android`, `upload`, `config`, `outputDirectory`, `errorsOnly` and the `included` of a scene are written by the controls of the panel;
     * the rest is written by the model. The choices are read when an export starts. A condition of an asset is one bool or one comparison, so every state the panel shows
     * is a field of its own.
     */
    struct ExportPanelView {
        BE_CLASS(ExportPanelView)

        /// The targets the next export makes; a ticked one that is not offered is skipped
        BE_REFLECT_FIELD bool desktop = true;
        BE_REFLECT_FIELD bool web = false;
        BE_REFLECT_FIELD bool android = false;
        /// What the desktop export makes: "Mac app" or "Desktop"
        BE_REFLECT_FIELD String desktopLabel = "Desktop";
        BE_REFLECT_FIELD ExportConfig config = ExportConfig::Debug;
        /// The folder of the package; empty is the export's default, a folder of `dist/` in the project
        BE_REFLECT_FIELD String outputDirectory;
        /// The export takes a choice of the target: there is another one than Desktop
        BE_REFLECT_FIELD bool offersPlatform = true;
        /// A web page can be exported: a package of the editor needs the web player it carries
        BE_REFLECT_FIELD bool offersWeb = true;
        /// An APK can be exported: only of an open project, and a package of the editor needs the Android player it carries
        BE_REFLECT_FIELD bool offersAndroid = false;
        /// The export takes a choice of the scenes: a project is exported with all of them
        BE_REFLECT_FIELD bool offersScenes = true;
        /// "Upload to builds" can be chosen: this computer has the tool and a project is open
        BE_REFLECT_FIELD bool offersUpload = false;
        /// The packages that succeed are sent to the person's builds; kept per computer
        BE_REFLECT_FIELD bool upload = false;
        /// The page that lists the builds, as the last send named it
        BE_REFLECT_FIELD String pageUrl;
        /// There is a page to open and nothing runs
        BE_REFLECT_FIELD bool offersPage = false;
        /// There is a result that can be sent now
        BE_REFLECT_FIELD bool offersSend = false;
        /// A send waits for the person's word, since the project's files were saved after its packages were made
        BE_REFLECT_FIELD bool uploadHeld = false;
        /// What is held and why; empty while nothing is
        BE_REFLECT_FIELD String staleUpload;
        /// The export takes a choice of Debug or Release: a package of the editor holds one build of its program
        BE_REFLECT_FIELD bool offersConfig = true;
        BE_REFLECT_FIELD String status;
        BE_REFLECT_FIELD PanelTextStyle statusStyle = PanelTextStyle::Normal;
        BE_REFLECT_FIELD bool running = false;
        BE_REFLECT_FIELD bool canStart = true;
        BE_REFLECT_FIELD bool canCancel = false;
        /// A target of the last export succeeded and nothing runs, so there is a package to open and to run
        BE_REFLECT_FIELD bool hasResult = false;
        BE_REFLECT_FIELD String resultFolder;
        /// The run had more than one target: `results` lists each, and the buttons of a single result are hidden
        BE_REFLECT_FIELD bool severalTargets = false;
        BE_REFLECT_FIELD Vector<ExportResultRow> results;
        /// There is a result and the run had one target
        BE_REFLECT_FIELD bool offersOpenFolder = false;
        /// `offersRun` and the run had one target
        BE_REFLECT_FIELD bool offersSingleRun = false;
        /// A result is one this computer can run: an APK is not
        BE_REFLECT_FIELD bool offersRun = false;
        /// There is a result that can be run now: a web one cannot while a server runs
        BE_REFLECT_FIELD bool canRun = false;
        /// A server of a web package runs, one that was told to stop too
        BE_REFLECT_FIELD bool serving = false;
        BE_REFLECT_FIELD bool canStop = false;
        /// The address the server listens on; empty until it says it
        BE_REFLECT_FIELD String serveUrl;
        BE_REFLECT_FIELD bool errorsOnly = false;
        BE_REFLECT_FIELD uint32_t errorCount = 0;
        BE_REFLECT_FIELD uint32_t warningCount = 0;
        BE_REFLECT_FIELD String countsText;
        /// An editor document has changes that are not saved: the export reads the saved files
        BE_REFLECT_FIELD bool hasUnsaved = false;
        BE_REFLECT_FIELD Vector<ExportSceneRow> scenes;
        /// The scenes cannot be listed, so none can be left out; `scenesProblem` says why
        BE_REFLECT_FIELD bool scenesUnread = false;
        BE_REFLECT_FIELD String scenesProblem;
        /// The assets were checked at least once: `checkSummary` and `findings` are of the last check
        BE_REFLECT_FIELD bool checked = false;
        BE_REFLECT_FIELD String checkSummary;
        /// Missing assets first, then unused files
        BE_REFLECT_FIELD Vector<ExportCheckRow> findings;
        BE_REFLECT_FIELD bool hasFindings = false;
        /// Why nothing can run on a device now, or what is waited for; empty while a run can start
        BE_REFLECT_FIELD String deviceNote;
        BE_REFLECT_FIELD bool hasDeviceNote = false;
        BE_REFLECT_FIELD bool canRefreshDevices = false;
        BE_REFLECT_FIELD Vector<ExportDeviceRow> devices;
        BE_REFLECT_FIELD bool hasDevices = false;
        /// The last run on a device in words
        BE_REFLECT_FIELD String deviceSummary;
        BE_REFLECT_FIELD bool hasDeviceSummary = false;
        /// The last run took a picture of the screen
        BE_REFLECT_FIELD bool hasDeviceScreenshot = false;
    };

    /**
     * @brief The model of the Export window: starts the export, follows its output and offers the result, with no ImGui
     *
     * What is exported: the running app; with a project open, the project, as an app of its own, its web page or its APK. The export is the script's, except
     * in a package of the editor that can export by itself (`GetExportPackage`), which exports the open project only: as its app, or as its web page or APK
     * when the package carries that player (`FindExportWebPlayer`, `FindExportAndroidPlayer`).
     * One export at a time, which makes the ticked targets one after another: a target that fails or is refused does not stop the rest. The process runs on while the panel is closed; its end and the
     * rest of its output are taken by the next `Update` or `PollProgress`. Destroying the model (a switch to Play mode) cancels it. The exit code of the export decides the state. A steady `Update`
     * with no new output allocates nothing. The documents are asked for unsaved changes and the scenes are listed when the panel opens, when the pointer comes back to it and when an export starts.
     * The assets are checked on command and at each start; a finding never stops an export.
     *
     * With "Upload to builds" ticked the targets that succeeded are then sent in one `put` (`Upload/CLAUDE.md`), a last phase of the same run.
     * Nothing is sent after a cancel. A result can be sent later too, as an operation of its own. A send of packages older than the project's
     * saved files is held, the run's too, until `export.uploadAnyway`.
     *
     * An agent follows the run as the job kind `export` (`ExportJobKind`): the operation serial moves once, when the run launches its first process, so only a start that took is a job.
     *
     * Running a web result starts a server with a log of its own: `export.stop`, a new export and the model's end stop it, closing the panel does
     * not. The script's server opens the browser itself; for the package's own the model does, unless no person sees the window.
     *
     * An APK of the last run can be run on a device by `adb` (`Device/CLAUDE.md`): an operation of its own, one at a time with the export and the send.
     * The list of devices is a process beside it, read when the panel opens, after an APK export and on `export.listDevices`.
     *
     * Commands (`EditorCommandIds`, run only while the panel is open): `export.start`, `export.cancel`, `export.openFolder`, `export.run`,
     * `export.stop`, `export.check`, `export.openPage`, `export.upload`, `export.uploadAnyway`, `export.listDevices`,
     * `export.runOnDevice` (a serial or nothing) and `export.openScreenshot`. `export.openFolder`, `export.run` and `export.upload`
     * take the name of a target's platform, or nothing.
     */
    class ExportPanelModel : public IPanelModel {
        BE_CLASS(ExportPanelModel)
        friend class ExportJobKind;

    public:
        /// Opens a URL with the system: the `file://` one of a folder, or the address of a served page
        using FolderOpener = MoveOnlyFunction<std::expected<void, String>(StringView url)>;
        /// Adds the scenes the registered games ask for
        using GameScenes = MoveOnlyFunction<void(Vector<PoolString>& names)>;

        ExportPanelModel();

        /// Registers the slot that draws the output, the progress source, the job kind `export` and `device_screenshot`; called once by the widget that hosts the model
        void Initialize() override;
        [[nodiscard]] TypedRef GetObject() override;
        void Update() override;
        void OnOpenChanged(bool open) override;
        bool RunCommand(StringView id, StringView argument) override;

        /// Takes the end and the new output of the export, so it holds while the panel is closed; the export that runs then, if one does
        [[nodiscard]] Optional<EditorProgress> PollProgress();

        /// Starts processes with @p launcher instead of SDL; it must outlive the model
        void SetLauncher(IExportLauncher& launcher) {
            _launcher = &launcher;
        }

        /// Exports as the package in @p folder does, instead of asking what the running program is in
        void SetPackage(const Path& folder) {
            _package = folder;
            _editorStale = true;
        }

        /// Writes the output to @p path instead of `export.log` in the editor's user folder; a server's output, a send's and the upload choice go
        /// beside it
        void SetLogPath(StringView path) {
            _logPath.assign(path.data(), path.size());
        }

        /// Takes the program to export from @p commandLine instead of CoreManager's; it must outlive the model
        void SetCommandLine(const CommandLine& commandLine) {
            _commandLine = &commandLine;
        }

        /// Reads the content of @p fileSystem (the script, the scenes, the checked assets) instead of CoreManager's; it must outlive the model
        void SetFileSystem(const FileSystem& fileSystem) {
            _fileSystem = &fileSystem;
            _editorStale = true;
        }

        /// Asks @p documents for unsaved changes instead of CoreManager's; it must outlive the model
        void SetDocuments(const EditorDocuments& documents) {
            _documents = &documents;
            _editorStale = true;
        }

        /// Registers the job kind `export` and `device_screenshot` with @p service instead of CoreManager's; it must outlive the model and be set before Initialize
        void SetControlService(ControlService& service) {
            _controlService = &service;
        }

        /// Sends with @p tool instead of the program this computer has; an empty one means it has none
        void SetUploadTool(StringView tool) {
            _uploadTool = String(tool.data(), tool.size());
            _editorStale = true;
        }

        void SetFolderOpener(FolderOpener opener) {
            _folderOpener = std::move(opener);
        }

        /// Asks @p scenes for the scenes of the games instead of AppManager
        void SetGameScenes(GameScenes scenes) {
            _gameScenes = std::move(scenes);
            _editorStale = true;
        }

        /// Whether the pointer is over the panel, told every frame it is drawn: coming back to it, the user may have saved or edited elsewhere
        void NotePointerOver(bool over) {
            _editorStale = _editorStale || (over && !_pointerOver);
            _pointerOver = over;
        }

        [[nodiscard]] const ExportPanelView& GetView() const {
            return _view;
        }

        [[nodiscard]] ExportState GetState() const {
            return _state;
        }

        /// The output of the running or the last export
        [[nodiscard]] const ExportLog& GetLog() const {
            return _log;
        }

    private:
        void Start();
        /// Starts the targets from `_current` on until one takes, and ends the run when none is left
        void LaunchNext();
        /// The error is why no process was started
        [[nodiscard]] std::expected<void, String> Launch(ExportPlatform platform);
        [[nodiscard]] std::expected<void, String> LaunchScript(const Path& project, ExportPlatform platform, StringView output);
        [[nodiscard]] std::expected<void, String> LaunchPackage(const Path& package, const Path& project, ExportPlatform platform, StringView output);
        /// The folder of the target @p platform: below the named one when the run has several, since an export replaces its folder whole
        [[nodiscard]] String OutputOf(ExportPlatform platform) const;
        [[nodiscard]] StringView LabelOf(ExportPlatform platform) const;
        /// Sends the targets that succeeded when the run was to, else ends it
        void FinishTargets();
        /// Starts a send of @p targets (indices into `_targets`); false when it did not start
        [[nodiscard]] bool StartSend(Vector<size_t> targets);
        void FinishSend(int exitCode);
        /// Sends the result of @p platform (empty: every one), or holds it when the files were saved since
        void Upload(StringView platform);
        void UploadHeld();
        /// A send that is an operation of its own, after the run
        void SendAlone(Vector<size_t> targets);
        void EndSendAlone();
        /// The targets of the last run that left a package and fit @p platform (empty: any)
        [[nodiscard]] Vector<size_t> FindPackages(StringView platform) const;
        /// Whether the project's saved files are not those the run started from
        [[nodiscard]] bool IsStale() const;
        void Hold(Vector<size_t> targets);
        void Release();
        /// The state, the reason and the result of the run from its targets
        void EndRun();
        /// Makes the export's log anew and follows it, keeping the lines of the run; its path
        [[nodiscard]] std::expected<String, String> StartLog();
        /// The same for a log at @p path
        [[nodiscard]] std::expected<String, String> FollowNewLog(String path);
        /// Takes the process of a start that took
        [[nodiscard]] std::expected<void, String> Adopt(std::expected<UniquePtr<IExportProcess>, String> process);
        void Cancel();
        /// Reads the new output of the export, and its end once it has one
        void PollExport();
        /// @p platform is the name of the target whose result is meant, empty for the first one that can
        void OpenFolder(StringView platform);
        void RunPackage(StringView platform);
        /// The first target of the last run that left a package and fits @p platform (empty: any); with @p runnable one that can be run now
        [[nodiscard]] const ExportTargetRun* FindResult(StringView platform, bool runnable) const;
        void OpenPage();
        /// The program that sends; empty without one
        [[nodiscard]] StringView UploadTool() const;
        /// Starts the server of the web result in @p folder
        void Serve(const String& folder);
        /// The script's server, or the package's own, over @p folder with its output in @p log
        [[nodiscard]] std::expected<UniquePtr<IExportProcess>, String> StartServer(const String& folder, const String& log);
        /// Opens the address the package's server wrote, in a run a person sees
        void OpenServedPage();
        /// Asks the server to end; `Update` takes the end
        void StopServer();
        void FinishServer(int exitCode);
        void Finish(int exitCode);
        void SetState(ExportState state);
        /// A problem with the result, shown in the status line until the state changes
        void ShowProblem(String problem);
        /// Makes the strings and the counts again when the output or the state moved
        void SyncView();
        void SyncStatus();
        void SyncResultRows();
        void SyncServerView();
        /// The file the export writes its output to; an error when there is no folder for it
        [[nodiscard]] std::expected<String, String> ExportLogPath() const;
        /// Reads again what the user may have changed elsewhere in the editor: the project, the unsaved documents and the scenes
        void RefreshFromEditor();
        /// What the choices of the view can be for what would be exported now
        void RefreshOffers();
        void RefreshUnsaved();
        /// Lists the scenes again, keeping the choice by name
        void RefreshScenes();
        /// A scene can be changed only while no export runs
        void SyncSceneRows();
        void CheckAssets();
        void ListDevices();
        /// Runs the APK of the last export on the device @p serial, empty for the only ready one
        void RunOnDevice(StringView serial);
        void FinishDeviceRun(int exitCode);
        void OpenScreenshot();
        /// The APK of the last run, else nothing; the error says why there is none
        [[nodiscard]] std::expected<const ExportTargetRun*, String> FindApk() const;
        /// A file of the run beside the export's log
        [[nodiscard]] std::expected<String, String> BesideLog(StringView name) const;
        void SyncDeviceView();
        [[nodiscard]] const FileSystem& Files() const;
        [[nodiscard]] IExportLauncher& Launcher();
        /// The folder of the editor's package when it exports by itself
        [[nodiscard]] const Optional<Path>& Package() const;

        ExportPanelView _view;
        ExportLog _log;
        ExportLog _serveLog{kMaxExportServeLogLines};
        ExportSlots _slots{*this};
        String _logPath;
        /// The export script the last export was started with
        String _script;
        /// Set by `SetPackage`
        Optional<Path> _package;
        /// Set by `SetUploadTool`
        Optional<String> _uploadTool;
        ExportUploadChoice _uploadChoice;
        ExportSend _send;
        /// Why the last send did not take everything
        String _uploadError;
        /// The project's files when the run started
        ExportInputStamp _stamp;
        /// The targets of a send that waits for `export.uploadAnyway`
        Vector<size_t> _held;
        /// Why the export failed
        String _reason;
        /// The targets of the last run
        Vector<ExportTargetRun> _targets;
        /// The target that runs, an index into `_targets`
        size_t _current = 0;
        /// The named output folder and the configuration the run started with
        String _startedOutput;
        ExportConfig _startedConfig = ExportConfig::Debug;
        FolderOpener _folderOpener;
        GameScenes _gameScenes;
        /// The scenes the user left out, kept while the list cannot be read
        Vector<String> _excluded;
        IExportLauncher* _launcher = nullptr;
        UniquePtr<IExportLauncher> _ownLauncher;
        UniquePtr<IExportProcess> _process;  // after the launchers: it dies first
        UniquePtr<IExportProcess> _server;   // after the launchers too
        ExportDevice _device;                // its list is a process, so after the launchers
        const CommandLine* _commandLine = nullptr;
        const FileSystem* _fileSystem = nullptr;
        const EditorDocuments* _documents = nullptr;
        ExportState _state = ExportState::Idle;
        /// The last export was the package's own, so its app is started without the script
        bool _startedInPackage = false;
        bool _stopRequested = false;
        /// The run was started to send what succeeds
        bool _sendWanted = false;
        /// The operation is a send of an earlier run's packages
        bool _sendAlone = false;
        /// The last send brought a package the builds did not have
        bool _sentNew = false;
        bool _uploadChoiceRead = false;
        /// The operation is a run on a device
        bool _deviceRun = false;
        /// The list of devices is due
        bool _listWanted = false;
        uint32_t _shownRevision = 0;
        bool _viewStale = true;
        bool _cancelRequested = false;
        /// The run made its job: one run is one operation of the job kind, however many processes it starts
        bool _runNoted = false;
        bool _editorStale = true;
        bool _pointerOver = false;
        EditorProgressHandle _progressSource;
        ControlService* _controlService = nullptr;
        ExportJobKind _jobKind{*this};
        ControlJobKindHandle _jobHandle;  // after the kind: the registration ends first
        ExportDeviceControl _deviceControl;
    };

}  // namespace BECore
