#include "Application.h"

#include <Application/ControlLinkPage.h>
#include <Application/FrameReportPage.h>
#include <Application/ReplayRequest.h>
#include <Application/TelemetryHost.h>
#include <Application/TelemetryTransport.h>
#include <Apps/AppManager.h>
#include <Apps/ReplayControl.h>
#include <BECore/Application/ApplicationConfig.h>
#include <BECore/Application/ApplicationFabric.h>
#include <BECore/Application/CommandLine.h>
#include <BECore/Application/FramePacingSettings.h>
#include <BECore/Application/RunMode.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/ControlSettings.h>
#include <BECore/Cook/CookCommand.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/FileSystem/EditLayer.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/FileWatchSetting.h>
#include <BECore/FileSystem/PackagedContent.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Lifecycle/AppLifecycle.h>
#include <BECore/Logger/ConsoleSink.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/MainWindow/IMainWindow.h>
#include <BECore/MainWindow/WindowTitle.h>
#include <BECore/Memory/FrameArena.h>
#include <BECore/Profiler/Alloc/AllocTracker.h>
#include <BECore/Profiler/FrameStats/FrameReport.h>
#include <BECore/Profiler/FrameStats/FrameStatsCollector.h>
#include <BECore/Profiler/Profiler.h>
#include <BECore/Profiler/ProfilerSettings.h>
#include <BECore/Profiler/ProfilerToggle.h>
#include <BECore/Reflection/OpenDeserializer.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Save/SaveStorage.h>
#include <BECore/Save/ScriptStore.h>
#include <BECore/Telemetry/Telemetry.h>
#include <BECore/Text/FontAtlasLibrary.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/Time/PlayPause.h>
#include <BECore/Time/Time.h>
#include <BECore/UI/UIBoxTextureCache.h>
#include <BECore/UI/UIStrings.h>
#include <BECore/Utils/EngineVersion.h>
#include <BECore/Utils/ToolProcess.h>
#include <BECore/Widgets/WidgetManager.h>
#include <CoreSDL/SDLApplication.h>
#include <Events/ApplicationEvents.h>
#include <Events/RenderEvents.h>
#include <Events/SDLEvents.h>
#include <LuauHost/ScriptControl.h>
#include <Physics/PhysicsDebugControl.h>
#include <Physics/PhysicsSimulationControl.h>
#include <Physics/PhysicsWalkControl.h>
#include <TaskSystem/TaskManager.h>
#if BE_WITH_EDITOR
#include <Widgets/EditorLayout/AppUpdate/AppUpdater.h>
#include <Widgets/EditorLayout/EditorSettings.h>
#include <Widgets/EditorLayout/ReleaseCheck.h>
#include <Widgets/Export/ExportLaunch.h>
#include <Widgets/Terminal/TerminalChatsHost.h>
#endif

namespace BECore {

    namespace {
#ifndef __EMSCRIPTEN__
        /// The frame report `--frame-report=N` asks for; null without the argument, or with a warning for a bad one
        [[nodiscard]] UniquePtr<FrameReport> ReadArgumentFrameReport() {
            const auto frames = FrameReport::FramesOfCommandLine(CoreManager::GetCommandLine());
            if (!frames) {
                LOG_WARNING("Frame report: {}", frames.error());
                return nullptr;
            }
            return *frames ? MakeUnique<FrameReport>(**frames) : nullptr;
        }
#endif

        /// The condition that turns ASSERT on (Assert/AssertMacros.h): the Debug builds, where FileWatchSetting::Auto watches
        constexpr bool kAssertsOn = ENGINE_ENABLE_ASSERTS != 0;
#if defined(__EMSCRIPTEN__)
        constexpr bool kIsWeb = true;
#else
        constexpr bool kIsWeb = false;
#endif

        /// Applies `--content-overlay=<dir>` to the FileSystem (it must run before the FileSystem initializes); false, with the reason in the log,
        /// when the flag has no value or the folder cannot be made
        bool ApplyContentOverlayFlag() {
            const Optional<CommandLineArgument> flag = CoreManager::GetCommandLine().Find(kContentOverlayFlag);
            if (!flag) {
                return true;
            }
            if (!flag->hasValue || flag->value.empty()) {
                LOG_ERROR("Content overlay: {} needs a folder: {}=<dir>", kContentOverlayFlag, kContentOverlayFlag);
                return false;
            }
            const auto set = CoreManager::GetFileSystem().SetContentOverlay(Path(flag->value));
            if (!set) {
                LOG_ERROR("Content overlay: {}", set.error());
                return false;
            }
            LOG_INFO("Content overlay: editor writes go to {}", CoreManager::GetFileSystem().GetContentOverlay().View());
            return true;
        }

        /// Says where the values of scripts live; @p sessionRun is a run with --record or --replay. Asked at the first use, not now
        void PlaceScriptStore(bool sessionRun) {
            CoreManager::GetScriptStore().SetLocationResolver([sessionRun] {
                const CommandLine& commandLine = CoreManager::GetCommandLine();
                const FileSystem& fileSystem = CoreManager::GetFileSystem();
                String packedName;
                if (IsProjectFromPagePack()) {
                    if (auto manifest = ReadProjectManifest(fileSystem.GetProjectFolder())) {
                        packedName = std::move(manifest->_name);
                    }
                }
                const ScriptStoreSurroundings surroundings{.sessionRun = sessionRun,
                                                           .webDirectory = PersistentSaveDirectory(),
                                                           .contentOverlay = commandLine.Find(kContentOverlayFlag) ? fileSystem.GetContentOverlay() : Path(),
                                                           .projectFolder = fileSystem.GetProjectFolder(),
                                                           .packedName = packedName,
                                                           .programPath = commandLine.GetProgramPath()};
                return ResolveScriptStoreLocation(surroundings, [](const char* application) { return PackageUserDirectory(application); });
            });
        }

        /// The last step of every shutdown: writes the trace and delivers the log
        void FinishProfilerAndLog() {
            if (const auto finished = Profiler::Finish(); !finished) {
                LOG_ERROR("Profiler: {}", finished.error());
            }
            // The sinks' flush too: the process may end without destroying them, and a buffered file would lose its last lines
            Logger::FlushOnMainThread();
        }
    }  // namespace

    struct Application::StartSettings {
        ApplicationConfigLoad load;  // the file as read, with what was wrong with it
        ControlSettings control;
        ApplicationConfig config;              // the file's, with the run mode and the pacing of this run
        RunMode resolvedMode = RunMode::Play;  // the mode that runs in this build
        bool manualClock = false;
#if BE_CONTROL_LINK
        Optional<ControlLinkSettings> pageLink;
#endif
    };

    Application::Application() = default;
    Application::~Application() = default;

    void Application::SetArguments(int argc, const char* const* argv) {
        _arguments.clear();
        for (int i = 1; i < argc && argv != nullptr; ++i) {
            _arguments.emplace_back(argv[i]);
        }
        CoreManager::GetCommandLine().Set(_arguments);
        if (argc > 0 && argv != nullptr && argv[0] != nullptr) {
            // Absolute now: a packaged program may move its working folder afterwards
            CoreManager::GetCommandLine().SetProgramPath(AbsoluteProgramPath(argv[0]));
        }
        if (auto folder = CurrentDirectory()) {
            CoreManager::GetCommandLine().SetStartFolder(*folder);
        }
        // Here, before anything can start a process that would inherit the secrets
        if (const Optional<String> handover = TakeEnvironmentVariable(kMcpHandoverVariable.data())) {
            _servers.SetHandover(ReadMcpHandoverText(*handover));
        }
    }

    void Application::SetEditorSwitchAllowed(bool allowed) {
        CoreManager::GetWidgetManager().SetDeveloperChords(allowed);
    }

    int Application::RunCook(const CookRequest& request) {
        CoreManager::GetInstance().OnCookInit(PassKey<Application>{});
        const int code = RunCookCommand(request, CoreManager::GetFileSystem());
        CoreManager::GetInstance().OnCookDeinit(PassKey<Application>{});
        return code;
    }

    bool Application::Initialize() {
        if (Start()) {
            return true;
        }
        if (_coreStarted) {
            LogEvent::Flush();  // nothing has flushed yet, and the shutdown's lines must not push the reason out of the buffer
            Finish();
        } else {
            _finished = true;
            // No logger yet: a flush with no sink drops what it drains
            const IntrusivePtr<ConsoleSink> console = New<ConsoleSink>();
            console->Initialize();
            FinishProfilerAndLog();
        }
        return false;
    }

    bool Application::Start() {
        // First: a trace covers the start-up, and a profiler flag that cannot be honoured stops the start before anything is built
        if (!StartProfiler()) {
            return false;
        }

        // True before the subscriptions: a QuitEvent during the start turns it off, and Start() answers with it
        _startedAt = std::chrono::steady_clock::now();
        _isRunning = true;
        SubscribeToEvents();

        if (!StartCoreServices()) {
            return false;
        }

        // Before the window exists: a flag that cannot be read should not cost a window and a loaded scene
        StartSettings settings;
        if (!ReadStartSettings(settings)) {
            return false;
        }
        // Before the app and the first frame: the app opens the telemetry channel, and the loop reads the clock from the start
        ApplyStartSettings(settings);

        if (!OpenWindow(settings)) {
            return false;
        }
        StartScenesAndApps(settings);

        // Last, so that the methods of the app layer are registered before the first client can ask for them
        if (!OpenToClients(settings)) {
            return false;
        }

        return _isRunning;
    }

    bool Application::StartProfiler() {
        BE_PROFILE_THREAD_ORDER("Main", 0);
        const auto profilerSettings = ResolveProfilerSettings(_arguments);
        if (!profilerSettings) {
            LOG_ERROR("Profiler: {}", profilerSettings.error());
            return false;
        }
        if (const auto started = Profiler::Start(*profilerSettings); !started) {
            LOG_ERROR("Profiler: {}", started.error());
            return false;
        }
        if constexpr (kProfilerStatsBuild) {
            // The web smoke waits for this line before it opens the overlay
            LOG_INFO("Profiler: stats build (zones in the frame ring while the overlay is open; Ctrl+Shift+P)");
        }
        return true;
    }

    void Application::SubscribeToEvents() {
        Subscribe<ApplicationEvents::QuitEvent, &Application::StopApplication>(this);
        Subscribe<ApplicationEvents::EndEditorRequestEvent, &Application::OnEndEditorRequest>(this);
#if BE_WITH_EDITOR
        if (CoreManager::GetWidgetManager().AllowsDeveloperChords()) {
            Subscribe<SDLEvents::SDLEventWrapper, &Application::OnSDLEvent>(this);
        } else {
            LOG_INFO("Run mode: no Ctrl+Shift+E or Ctrl+Shift+P in this package");
        }
#endif
        _servers.SubscribeToRequests();
    }

    bool Application::StartCoreServices() {
        // The overlay first: the FileSystem takes it before it initializes
        if (!ApplyContentOverlayFlag()) {
            return false;
        }

        _coreStarted = true;  // before the call: from here on a failed start takes the whole shutdown
        CoreManager::GetInstance().OnApplicationPreInit({});

        LOG_INFO("App started");
        LOG_INFO("Engine version {}", kEngineVersion);
#ifdef __EMSCRIPTEN__
        _frameReport = ReadPageFrameReport();
#else
        _frameReport = ReadArgumentFrameReport();
#endif
        return true;
    }

    bool Application::ReadStartSettings(StartSettings& settings) const {
        settings.load = LoadApplicationConfig();
        const ApplicationConfigLoad& load = settings.load;
        auto controlSettings = ResolveControlSettings(_arguments, load);
        if (!controlSettings) {
            LOG_ERROR("Control API: {}", controlSettings.error().message);
            return false;
        }

        // The sockets may be missing from the build, or the app may not have declared the server (a release build of a game)
        if (!BE_WITH_REMOTE_CONTROL || !_servers.IsAllowed()) {
            if (controlSettings->enabled) {
                LOG_ERROR("Control API: not available in this build");
                return false;
            }
            if (controlSettings->mcp) {
                LOG_ERROR("MCP: not available in this build");
                return false;
            }
        }

        // The run mode of this run: a flag beats the file's `mode` (CoreManager::OnApplicationInit hands it to the widgets)
        const auto requestedMode = RequestedRunMode(load.config._mode, _arguments);
        if (!requestedMode) {
            LOG_ERROR("Run mode: {}", requestedMode.error());
            return false;
        }
        const auto requestedPacing = RequestedFramePacing(load.config._framePacing._mode, _arguments);
        if (!requestedPacing) {
            LOG_ERROR("Frame pacing: {}", requestedPacing.error());
            return false;
        }
        settings.control = std::move(*controlSettings);
        settings.config = load.config;
        settings.config._mode = *requestedMode;
        settings.config._framePacing._mode = *requestedPacing;
        // Resolved without the warning: the widgets resolve and warn once
        settings.resolvedMode = kEditorBuilt ? *requestedMode : RunMode::Play;
        return true;
    }

    void Application::ApplyStartSettings(StartSettings& settings) {
        const ControlSettings& control = settings.control;
        CoreManager::GetFrameDemand().Configure(MakeFramePacingParams(settings.config._framePacing));
        if (settings.config._framePacing._mode == FramePacingMode::OnDemand) {
            LOG_INFO("Frame pacing: on demand");
        }

        // The control fields stopped the start-up already; what is left is every other field (`mode`, `type`, `renderer`, `path`)
        LogDeserializeErrors("ApplicationConfig", settings.load.errors, settings.load.warnings);
        LogDeserializeErrors("Command line", {}, control.warnings);

        if (settings.config._taskFrameBudgetMs >= 0.0) {
            CoreManager::GetTaskManager().SetFrameBudget(std::chrono::duration_cast<TaskManager::Duration>(std::chrono::duration<double, std::milli>(settings.config._taskFrameBudgetMs)));
        }

        settings.manualClock = control.manualClock;
#if BE_CONTROL_LINK
        // A page has an address instead of a command line: `controlClock=manual` is its --manual-clock
        settings.pageLink = ReadPageControlLinkSettings();
        settings.manualClock = settings.manualClock || (settings.pageLink && settings.pageLink->manualClock);
#endif

        // A run that a tool drives is no session of a player
        CoreManager::GetTelemetry().SetSuppressed(control.headless || settings.manualClock || !control.replayPath.empty());
        CoreManager::GetTelemetry().SetHost(MakeUnique<TelemetryHost>());
        CoreManager::GetTelemetry().SetTransport(MakeTelemetryTransport(_telemetryUrl, _telemetryKey));

        CoreManager::GetControlService().SetManualClock(settings.manualClock);
        if (settings.manualClock) {
            CoreManager::GetPause().SetPaused(true);  // a manual clock is a pause that only `step` advances
        }

        _headless = control.headless;
        _servers.SetHeadless(control.headless);
        _skipSteppedPictures = control.headless && !control.drawSteps;
        _controlFromStart = control.enabled;
        _idleExit = ControlIdleExit(std::chrono::seconds(control.idleExitSeconds));
        _clearColor = settings.config._clearColor;
    }

    bool Application::OpenWindow(const StartSettings& settings) {
        ApplicationOptions options;
        options.headless = settings.control.headless;
        options.windowSize = settings.control.windowSize;
        options.density = settings.control.density;
        options.backend = settings.control.backend;
        options.hiddenWindow = settings.control.hiddenWindow;
        if (StringView(settings.config._type) == kSdlApplicationType) {
            return CreateSdlApplication(settings.config, options);
        }
        // An app's own IApplicationFabric still starts through the deprecated factory
#if defined(_MSC_VER) && !defined(__clang__)
#pragma warning(push)
#pragma warning(disable : 4996)
#else
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#endif
        return ApplicationFabric::GetInstance().Create(settings.config, options);
#if defined(_MSC_VER) && !defined(__clang__)
#pragma warning(pop)
#else
#pragma GCC diagnostic pop
#endif
    }

    void Application::StartScenesAndApps(const StartSettings& settings) {
        // Before the widgets, so that what they create can watch
        const bool watchFiles = ShouldWatchFiles(settings.config._fileWatch, settings.resolvedMode, kAssertsOn, kIsWeb);
        CoreManager::GetInstance().StartFileWatching({}, watchFiles);
        LOG_INFO("File watching: {}", watchFiles ? "on" : "off");

        const bool sessionRun = !settings.control.replayPath.empty() || CoreManager::GetCommandLine().Find(kRecordArgument).has_value();
        PlaceScriptStore(sessionRun);  // before the scenes load: their scripts may ask at once
        if (CoreManager::GetCommandLine().HasFlag(kTestValuesFlag)) {
            CoreManager::GetScriptStore().KeepToTestSide();
        }

        CoreManager::GetInstance().OnApplicationInit({}, settings.config._mode);

        // A program with the editor starts with its scenes edited. The Play mode plays them without being asked, a replay or a recording needs the app too
        if constexpr (kEditorBuilt) {
            PlaySession& play = CoreManager::GetPlaySession();
            play.BeginEditing();
            if (sessionRun) {
                play.RequestPlay();
            }
        }

        // Here and not in CoreManager with the other methods: BECore knows nothing of the physics or the scripts
        RegisterPhysicsDebugControl(CoreManager::GetControlService());
        RegisterPhysicsSimulationControl(CoreManager::GetControlService());
        RegisterPhysicsWalkControl(CoreManager::GetControlService());
        RegisterScriptControl(CoreManager::GetControlService());

        // After OnApplicationInit: the app reads its configs and registers control methods.
        AppManager::GetInstance().Initialize();
        UpdateWindowTitle();
    }

    bool Application::OpenToClients(StartSettings& settings) {
#if BE_WITH_REMOTE_CONTROL
        if (settings.control.enabled && !_servers.StartControlServer(settings.control.port)) {
            return false;
        }
        if (settings.control.mcp) {
            if (settings.resolvedMode != RunMode::Editor) {
                LOG_WARNING("MCP: not started, the Play run mode has no editor to serve");
            }
#if BE_WITH_EDITOR
            else if (!_servers.StartMcpServer(settings.control.mcpPort)) {
                return false;
            }
#endif
        }
#if BE_WITH_EDITOR
        else if (settings.resolvedMode == RunMode::Editor) {
            _servers.AutostartMcp();
        }
#endif
#endif
#if BE_CONTROL_LINK
        if (settings.pageLink) {
            _controlLink = StartPageControlLink(CoreManager::GetControlService(), std::move(*settings.pageLink));
        }
#endif

        if (!settings.control.replayPath.empty()) {
            PostReplay(settings.control.replayPath, settings.control.replayExit);
        }
        return true;
    }

    void Application::PostReplay(const String& path, bool quitWhenDone) {
        // Answered on the main thread, from a frame or from Shutdown(); the application outlives the control service
        ControlService& control = CoreManager::GetControlService();
        const auto onAnswer = [this, quitWhenDone](const String& text) {
            const ReplayOutcome outcome = ReadReplayAnswer(text);
            switch (outcome.kind) {
                case ReplayOutcomeKind::Played:
                    LOG_INFO("Replay: {} entries played", outcome.entries);
                    break;
                case ReplayOutcomeKind::ShuttingDown:
                    return;  // the application ended before the replay did: nothing to report, and the exit code stays
                case ReplayOutcomeKind::Failed:
                    LOG_ERROR("Replay: {} {}", outcome.isMismatch ? "mismatch" : "failed", outcome.detail);
                    SetExitCode(1);
                    break;
            }
            if (quitWhenDone) {
                ApplicationEvents::QuitEvent::Emit();
            }
        };
        control.Post(MakeReplayRequestText(path), onAnswer, control.OpenLocalClient(kReplayClientName));
    }

    void Application::Run() {
        while (RunFrame()) {
        }
        Finish();
    }

    bool Application::RunFrame() {

        ControlService& control = CoreManager::GetControlService();
        // Between two iterations, whatever their kind, so that a call that asked has its answer: at once, or after the frames it waits for
        if (_endRequest && !(_endRequest->afterCall && control.HasPendingCall())) {
            ServeEndRequest();
            if (!_isRunning) {
                return false;
            }
        }
#if BE_CONTROL_LINK
        // Before either Drain() of a frame: the idle pass of the manual clock needs the requests too
        if (_controlLink) {
            _controlLink->Poll(std::chrono::steady_clock::now());
        }
#endif

        // Before every kind of iteration, idle ones too: a terminal agent is a program beside this one, and its edit group ends here, once it has gone quiet
        _servers.CommitIdleGroups();

        PlayPause& pause = CoreManager::GetPause();
        Time& time = CoreManager::GetTime();
        if (CoreManager::GetLifecycle().IsInBackground()) {
            // No GPU work in the background (a phone may have taken the surface); the events still come, and with them the return
            BE_PROFILE_SCOPE("Background");
            CoreManager::GetInstance().RunIdleCycle();
            Logger::FlushOnMainThread();
            return _isRunning;
        }
        if (control.IsManualClock() && !pause.IsStepDue()) {
            // Game time moves only for the frames that a `step` asks for; in between the window and the requests stay alive
            BE_PROFILE_SCOPE("Idle");
            CoreManager::GetInstance().RunIdleCycle();
            PublishControlStatus();
            Logger::FlushOnMainThread();
            return _isRunning;
        }
        CoreManager& core = CoreManager::GetInstance();
        // An app with frames on demand would sleep and never complete the report
        if (_frameReport) {
            CoreManager::GetFrameDemand().Request();
        }
        const auto now = std::chrono::steady_clock::now();
        if (const FramePlan plan = core.PlanFrame(now); plan.kind != FramePlanKind::Frame) {
            // Nobody asks for a frame: nothing is updated or drawn, and the window keeps its picture
            BE_PROFILE_SCOPE("Sleep");
            core.RunSleepCycle(plan, [] { return std::chrono::steady_clock::now(); });
            UpdateTelemetry(std::chrono::steady_clock::now());
            PublishControlStatus();
            Logger::FlushOnMainThread();
            return _isRunning;
        }
        core.BeginDemandedFrame(now);
        // The first thing of a frame: what kind of frame it is decides the clock and, in OnGameCycle, what the app does
        const FrameDecision frame = pause.BeginFrame();
        switch (frame.kind) {
            case FrameKind::Running:
                time.Tick({});
                break;
            case FrameKind::Stepped:
                time.Advance(frame.seconds);
                break;
            case FrameKind::Held:
                time.Hold();
                break;
        }
        BE_PROFILE_SCOPE("Frame");
        FrameStatsCollector& frameStats = CoreManager::GetFrameStats();
        frameStats.BeginFrame(frame.kind == FrameKind::Held);
        // Outside every stage of OnGameCycle but inside cpuMs: the Vulkan backend times FrameStage::Wait in here
        RenderEvents::NewFrameEvent::Emit();
        // Before any widget draws: the frame starts as the clear colour, whatever the run mode and the widgets are
        if (const IntrusivePtr<IRenderer>& renderer = CoreManager::GetRenderer()) {
            BE_PROFILE_SCOPE("BeginFrame");
            // Only the manual clock's steps: a held frame or a paused real clock is what a person or a client is looking at
            renderer->SetPictureSkipped(_skipSteppedPictures && control.IsManualClock() && frame.kind == FrameKind::Stepped);
            renderer->BeginFrame(_clearColor);
        }
        CoreManager::GetInstance().OnGameCycle({}, frame.kind);
        {
            BE_PROFILE_SCOPE("Present");
            const FrameStatsCollector::StageScope present(frameStats, FrameStage::Present);
            RenderEvents::RenderPresentEvent::Emit();
        }
        {
            const IntrusivePtr<IRenderer>& renderer = CoreManager::GetRenderer();
            frameStats.EndFrame(renderer ? renderer->TakeRenderCounters() : RenderCounters{}, AllocTracker::GetTotals());
        }
        if (const FrameStats* finished = frameStats.GetLast(); _frameReport && finished != nullptr) {
            if (const Optional<String> line = _frameReport->Add(*finished)) {
                LOG_INFO("{}", *line);
                _frameReport.reset();
            }
        }
        ReportFrameToTelemetry();
        UpdateTelemetry(std::chrono::steady_clock::now());
#if BE_WITH_EDITOR
        // The only safe point to replace the widgets: the frame is over, so no widget is inside its own call and no ImGui frame is open.
        // The manual-clock idle branch above never gets here, because no frame is open there either
        CoreManager::GetWidgetManager().ApplyPendingMode();
#endif
        UpdateWindowTitle();  // after ApplyPendingMode: the mode and an app switch both show here
        PublishControlStatus();
        Logger::FlushOnMainThread();
        control.EndFrame();
        core.EndDemandedFrame();  // after the frame end hooks and the deferred calls, which may still change what is shown
        // Again: the frame-end hooks and the deferred calls log after the flush above, which the hooks read, and the next iteration may sleep first
        Logger::FlushOnMainThread();
        // After everything that may still take frame memory: the frame-end hooks, and frameStats.EndFrame, which reads the use of the whole frame
        FrameArena::Advance();
        BE_PROFILE_FRAME();
        return _isRunning;
    }

    void Application::ReportFrameToTelemetry() {
        Telemetry& telemetry = CoreManager::GetTelemetry();
        const PoolString language = CoreManager::GetUIStrings().GetLanguage();
        if (_startedAt) {
            TelemetryEnvironment environment{.language = language};
            if (const IntrusivePtr<IMainWindow>& window = CoreManager::GetMainWindow()) {
                environment.windowWidth = window->GetWidth();
                environment.windowHeight = window->GetHeight();
                environment.pixelDensity = window->GetPixelDensity();
                environment.displayScale = window->GetDisplayScale();
            }
            telemetry.RecordLoaded(environment, std::chrono::duration<double>(std::chrono::steady_clock::now() - *_startedAt).count());
            _startedAt.reset();
        }
        if (const FrameStats* const frame = CoreManager::GetFrameStats().GetLast()) {
            telemetry.AddFrame(*frame, language);
        }
    }

    void Application::UpdateTelemetry(std::chrono::steady_clock::time_point now) {
        Telemetry& telemetry = CoreManager::GetTelemetry();
        telemetry.Update(now);
        if (const auto due = telemetry.GetNextUpdate()) {
            CoreManager::GetFrameDemand().WakeAt(*due);
        }
    }

    void Application::UpdateWindowTitle() {
        const IntrusivePtr<IMainWindow>& window = CoreManager::GetMainWindow();
        if (!window) {
            return;
        }
        const IApp* app = AppManager::GetInstance().GetSelected();
        const PoolString appName = app != nullptr ? app->GetName() : PoolString();
        const bool editorMode = CoreManager::GetWidgetManager().GetMode() == RunMode::Editor;
        if (_titleApplied && appName == _titleApp && editorMode == _titleEditor) {
            return;
        }
        _titleApplied = true;
        _titleApp = appName;
        _titleEditor = editorMode;
        window->SetTitle(ComposeWindowTitle(window->GetConfiguredTitle(), appName.ToStringView(), editorMode));
    }

    void Application::PublishControlStatus() {
        _servers.PublishStatus();
        if (_idleExit.Update(CoreManager::GetControlService(), std::chrono::steady_clock::now())) {
            LOG_INFO("Control API: no use for {} s, quitting ({}=0 keeps the app)", _idleExit.GetLimit().count(), ControlArguments::kIdleExit);
            ApplicationEvents::QuitEvent::Emit();
        }
    }

    void Application::Finish() {
        ASSERT(!_finished, "Application::Finish() must run once");
        _finished = true;
        Cleanup();
    }

#if BE_WITH_EDITOR
    void Application::OnSDLEvent(const SDLEvents::SDLEventWrapper& event) const {
        const SDL_KeyboardEvent& key = event.event.key;
        if (event.event.type != SDL_EVENT_KEY_DOWN || !IsEditorToggle(key.key, key.mod, key.repeat)) {
            return;
        }
        if (_headless) {
            LOG_WARNING("Run mode: Ctrl+Shift+E ignored, a headless run gets no keys");
            return;
        }
        if (!CoreManager::GetLifecycle().OfferLeave(LeaveKind::ModeSwitch)) {
            CoreManager::GetWidgetManager().RequestToggle();
        }
    }
#endif

    void Application::Cleanup() {
        _servers.Stop();
#if BE_CONTROL_LINK
        _controlLink.reset();  // as the server, before ControlService::Shutdown
#endif
        AppManager::GetInstance().Shutdown();
        CoreManager::GetTelemetry().Close();                // after the app, whose last events it stores
        CoreManager::GetTelemetry().SetTransport(nullptr);  // its thread ends while the services it logs through are still up
        // The glyph pages, the box textures and the widgets own GPU objects (a texture, the viewport's target, ImGui's descriptors): they go before
        // the renderer's own cleanup destroys the device. Direct calls, not handlers of ApplicationCleanUpEvent: the event channel
        // calls the handlers in the reverse order of the subscription, so the renderer's Destroy would run first
        CoreManager::GetFontAtlasLibrary().Clear();
        CoreManager::GetUIBoxTextureCache().Clear();
        CoreManager::GetWidgetManager().DestroyAll();
#if BE_WITH_EDITOR
        // After the widgets, whose menu drives them: a request or a step still under way ends here, not in the statics at exit
        Optional<PendingAppInstall> appInstall;
        if (AppUpdater::IsInstanceCreated()) {
            appInstall = AppUpdater::GetInstance().TakePendingInstall();
            AppUpdater::DestroyInstance();
        }
        ReleaseCheck::DestroyInstance();
        // After the widgets, whose chat windows hold its list: the chats' programs end here
        TerminalChatsHost::DestroyInstance();
        // After the widgets: the destructor of the editor's layout widget stores the workspace into that folder
        RemoveEditorRunDirectory();
#endif
        ApplicationEvents::ApplicationCleanUpEvent::Emit();
        CoreManager::GetInstance().OnApplicationDeinit({});
#if BE_WITH_EDITOR
        // No thread reads the bundle any more, and the log still writes
        if (appInstall) {
            InstallAppUpdate(*appInstall, &StartDetachedProgram);
        }
#endif
        LOG_INFO("App stopped");
        // After the deinit: the worker threads have been joined, so every zone is complete in the trace
        FinishProfilerAndLog();
    }

    void Application::StopApplication() {
        _isRunning = false;
    }

    void Application::OnEndEditorRequest(const ApplicationEvents::EndEditorRequestEvent& event) {
        _endRequest = EndRequest{event.relaunch, event.projectFolder, CoreManager::GetControlService().IsInCall()};
    }

    void Application::ServeEndRequest() {
        const EndRequest request = std::move(*_endRequest);
        _endRequest.reset();
        if (request.relaunch) {
            if (const auto started = StartReplacingProgram(request.projectFolder); !started) {
                LOG_ERROR("Editor: not restarted: {}", started.error());
                return;
            }
            LOG_INFO("Editor: restarting");
        }
        StopApplication();
    }

    std::expected<void, String> Application::StartReplacingProgram(StringView projectFolder) {
#if BE_WITH_EDITOR
        const auto program = ResolveExportExecutable(CoreManager::GetCommandLine().GetProgramPath());
        if (!program) {
            return std::unexpected(program.error());
        }
        EditorRelaunch relaunch;
        const StringView startFolder = CoreManager::GetCommandLine().GetStartFolder();
        relaunch.startFolder.assign(startFolder.data(), startFolder.size());
        if (!projectFolder.empty()) {
            relaunch.projectFolder = String(projectFolder.data(), projectFolder.size());
        }
        Vector<EnvironmentVariable> environment;
        _servers.SuspendForRelaunch(_controlFromStart, relaunch, environment);
        Vector<String> command{*program};
        for (String& argument : MakeRelaunchArguments({_arguments.data(), _arguments.size()}, relaunch)) {
            command.push_back(std::move(argument));
        }
        const auto started = StartDetachedProgramWith({command.data(), command.size()}, {environment.data(), environment.size()});
        if (!started) {
            _servers.ResumeAfterFailedRelaunch();
        }
        return started;
#else
        static_cast<void>(projectFolder);
        return std::unexpected(String("only an editor restarts itself"));
#endif
    }

}  // namespace BECore
