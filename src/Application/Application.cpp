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
#include <BECore/Mcp/McpTable.h>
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
#include <Events/ApplicationEvents.h>
#include <Events/RenderEvents.h>
#include <Events/SDLEvents.h>
#include <LuauHost/ScriptControl.h>
#include <Physics/PhysicsDebugControl.h>
#include <Physics/PhysicsSimulationControl.h>
#include <Physics/PhysicsWalkControl.h>
#include <TaskSystem/TaskManager.h>
#if BE_WITH_REMOTE_CONTROL
#include <RemoteControl/McpServer.h>
#include <RemoteControl/WebSocketServer.h>
#endif
#if BE_WITH_EDITOR
#include <Widgets/EditorLayout/AppUpdate/AppUpdater.h>
#include <Widgets/EditorLayout/EditorSettings.h>
#include <Widgets/EditorLayout/ReleaseCheck.h>
#include <Widgets/Export/ExportLaunch.h>
#include <Widgets/McpConnect/McpConnectHost.h>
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

#if BE_WITH_REMOTE_CONTROL
        /// How long an answer of the control API has to leave before the server is stopped
        constexpr std::chrono::milliseconds kControlFlushLimit{2'000};
#endif

#if BE_WITH_REMOTE_CONTROL && BE_WITH_EDITOR
        /// In the editor's folder of the person: what the MCP clients post with
        constexpr StringView kMcpTokenFile = "mcp-token";
        /// Under the editor's folder: the journal of the MCP calls
        constexpr StringView kMcpJournalFolder = "journal";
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
            LogEvent::Flush();
        }
    }  // namespace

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
            _startFolder = std::move(*folder);
        }
        // Here, before anything can start a process that would inherit the secrets
        if (const Optional<String> handover = TakeEnvironmentVariable(kMcpHandoverVariable.data())) {
            _handover = ReadMcpHandoverText(*handover);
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

        _startedAt = std::chrono::steady_clock::now();
        _isRunning = true;
        Subscribe<ApplicationEvents::QuitEvent, &Application::StopApplication>(this);
        Subscribe<ApplicationEvents::EndEditorRequestEvent, &Application::OnEndEditorRequest>(this);
#if BE_WITH_EDITOR
        if (CoreManager::GetWidgetManager().AllowsDeveloperChords()) {
            Subscribe<SDLEvents::SDLEventWrapper, &Application::OnSDLEvent>(this);
        } else {
            LOG_INFO("Run mode: no Ctrl+Shift+E or Ctrl+Shift+P in this package");
        }
#endif
#if BE_WITH_REMOTE_CONTROL
        Subscribe<ApplicationEvents::StartControlServerRequestEvent, &Application::OnStartControlServerRequest>(this);
#endif
#if BE_WITH_REMOTE_CONTROL && BE_WITH_EDITOR
        Subscribe<ApplicationEvents::StartMcpServerRequestEvent, &Application::OnStartMcpServerRequest>(this);
        Subscribe<ApplicationEvents::StopMcpServerRequestEvent, &Application::OnStopMcpServerRequest>(this);
#endif

        if (!ApplyContentOverlayFlag()) {
            return false;
        }

        _coreStarted = true;
        CoreManager::GetInstance().OnApplicationPreInit({});

        LOG_INFO("App started");
        LOG_INFO("Engine version {}", kEngineVersion);
#ifdef __EMSCRIPTEN__
        _frameReport = ReadPageFrameReport();
#else
        _frameReport = ReadArgumentFrameReport();
#endif

        // Before the window exists: a flag that cannot be read should not cost a window and a loaded scene
        const ApplicationConfigLoad load = LoadApplicationConfig();
        const auto controlSettings = ResolveControlSettings(_arguments, load);
        if (!controlSettings) {
            LOG_ERROR("Control API: {}", controlSettings.error().message);
            return false;
        }

        // The sockets may be missing from the build, or the app may not have declared the server (a release build of a game)
        if (!BE_WITH_REMOTE_CONTROL || !_controlServerAllowed) {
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
        ApplicationConfig config = load.config;
        config._mode = *requestedMode;
        config._framePacing._mode = *requestedPacing;
        CoreManager::GetFrameDemand().Configure(MakeFramePacingParams(config._framePacing));
        if (config._framePacing._mode == FramePacingMode::OnDemand) {
            LOG_INFO("Frame pacing: on demand");
        }

        // The control fields stopped the start-up above; what is left is every other field (`mode`, `type`, `renderer`, `path`)
        LogDeserializeErrors("ApplicationConfig", load.errors, load.warnings);
        LogDeserializeErrors("Command line", {}, controlSettings->warnings);

        if (load.config._taskFrameBudgetMs >= 0.0) {
            CoreManager::GetTaskManager().SetFrameBudget(std::chrono::duration_cast<TaskManager::Duration>(std::chrono::duration<double, std::milli>(load.config._taskFrameBudgetMs)));
        }

        bool manualClock = controlSettings->manualClock;
#if BE_CONTROL_LINK
        // A page has an address instead of a command line: `controlClock=manual` is its --manual-clock
        Optional<ControlLinkSettings> pageLink = ReadPageControlLinkSettings();
        manualClock = manualClock || (pageLink && pageLink->manualClock);
#endif

        // A run that a tool drives is no session of a player. Before the app, which opens the channel
        CoreManager::GetTelemetry().SetSuppressed(controlSettings->headless || manualClock || !controlSettings->replayPath.empty());
        CoreManager::GetTelemetry().SetHost(MakeUnique<TelemetryHost>());
        CoreManager::GetTelemetry().SetTransport(MakeTelemetryTransport(_telemetryUrl, _telemetryKey));

        // Before the first frame: the loop reads it from the start
        CoreManager::GetControlService().SetManualClock(manualClock);
        if (manualClock) {
            CoreManager::GetPause().SetPaused(true);  // a manual clock is a pause that only `step` advances
        }

        _headless = controlSettings->headless;
        _skipSteppedPictures = controlSettings->headless && !controlSettings->drawSteps;
        _controlFromStart = controlSettings->enabled;
        _idleExit = ControlIdleExit(std::chrono::seconds(controlSettings->idleExitSeconds));
        _clearColor = config._clearColor;

        ApplicationOptions options;
        options.headless = controlSettings->headless;
        options.windowSize = controlSettings->windowSize;
        options.density = controlSettings->density;
        options.backend = controlSettings->backend;
        options.hiddenWindow = controlSettings->hiddenWindow;
        if (!ApplicationFabric::GetInstance().Create(config, options)) {
            return false;
        }

        // Resolved without the warning: the widgets resolve and warn once. After the config is final and before the widgets, so what they create can watch
        const RunMode resolvedMode = kEditorBuilt ? config._mode : RunMode::Play;
        const bool watchFiles = ShouldWatchFiles(config._fileWatch, resolvedMode, kAssertsOn, kIsWeb);
        CoreManager::GetInstance().StartFileWatching({}, watchFiles);
        LOG_INFO("File watching: {}", watchFiles ? "on" : "off");

        const bool sessionRun = !controlSettings->replayPath.empty() || CoreManager::GetCommandLine().Find(kRecordArgument).has_value();
        PlaceScriptStore(sessionRun);  // before the scenes load: their scripts may ask at once
        if (CoreManager::GetCommandLine().HasFlag(kTestValuesFlag)) {
            CoreManager::GetScriptStore().KeepToTestSide();
        }

        CoreManager::GetInstance().OnApplicationInit({}, config._mode);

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

        // Last, so that the methods of the app layer are registered before the first client can ask for them
#if BE_WITH_REMOTE_CONTROL
        if (controlSettings->enabled && !StartControlServer(controlSettings->port)) {
            return false;
        }
        if (controlSettings->mcp) {
            if (resolvedMode != RunMode::Editor) {
                LOG_WARNING("MCP: not started, the Play run mode has no editor to serve");
            }
#if BE_WITH_EDITOR
            else if (!StartMcpServer(controlSettings->mcpPort)) {
                return false;
            }
#endif
        }
#if BE_WITH_EDITOR
        else if (resolvedMode == RunMode::Editor) {
            AutostartMcp();
        }
#endif
#endif
#if BE_CONTROL_LINK
        if (pageLink) {
            _controlLink = StartPageControlLink(CoreManager::GetControlService(), std::move(*pageLink));
        }
#endif

        if (!controlSettings->replayPath.empty()) {
            PostReplay(controlSettings->replayPath, controlSettings->replayExit);
        }

        return _isRunning;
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

#if BE_WITH_REMOTE_CONTROL && BE_WITH_EDITOR
        // Before every kind of iteration, idle ones too: a terminal agent is a program beside this one, and its edit group ends here, once it has gone quiet
        if (_mcpServer) {
            _mcpServer->CommitIdleGroups(std::chrono::steady_clock::now());
        }
#endif

        PlayPause& pause = CoreManager::GetPause();
        Time& time = CoreManager::GetTime();
        if (CoreManager::GetLifecycle().IsInBackground()) {
            // No GPU work in the background (a phone may have taken the surface); the events still come, and with them the return
            BE_PROFILE_SCOPE("Background");
            CoreManager::GetInstance().RunIdleCycle();
            LogEvent::Flush();
            return _isRunning;
        }
        if (control.IsManualClock() && !pause.IsStepDue()) {
            // Game time moves only for the frames that a `step` asks for; in between the window and the requests stay alive
            BE_PROFILE_SCOPE("Idle");
            CoreManager::GetInstance().RunIdleCycle();
            PublishControlStatus();
            LogEvent::Flush();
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
            LogEvent::Flush();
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
        LogEvent::Flush();
        control.EndFrame();
        core.EndDemandedFrame();  // after the frame end hooks and the deferred calls, which may still change what is shown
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
        ControlService& control = CoreManager::GetControlService();
#if BE_WITH_REMOTE_CONTROL
        if (_controlServer) {
            control.SetServerStatus({_controlServer->IsRunning(), _controlServer->GetPort(), _controlServer->GetClientCount()});
        }
#endif
        if (_idleExit.Update(control, std::chrono::steady_clock::now())) {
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

#if BE_WITH_REMOTE_CONTROL
    bool Application::StartControlServer(uint16_t port) {
        _controlServer = MakeUnique<WebSocketServer>(CoreManager::GetControlService());
        const auto started = _controlServer->Start(port);
        if (!started) {
            LOG_ERROR("Control API: {}", started.error().message);
            _controlServer.reset();
            return false;
        }
        return true;
    }

    void Application::OnStartControlServerRequest() {
        if (_controlServer || _headless) {
            return;
        }
        if (!_controlServerAllowed) {
            LOG_WARNING("Control API: not available in this build");
            return;
        }
        // The default port first, so a client that knows it (an agent, the MCP server) finds the editor; another process may hold it
        if (StartControlServer(kDefaultControlPort) || StartControlServer(0)) {
            LOG_INFO("Control API: started on request on port {}", _controlServer->GetPort());
            PublishControlStatus();
        }
    }
#endif

#if BE_WITH_REMOTE_CONTROL && BE_WITH_EDITOR
    bool Application::StartMcpServer(Optional<uint16_t> port) {
        auto table = McpTable::LoadEngine(CoreManager::GetFileSystem());
        if (!table) {
            LOG_ERROR("MCP: {}", table.error());
            return false;
        }
        const Path folder = EditorUserDirectory();
        McpServerSettings settings;
        settings.token = LoadOrCreateMcpToken(folder.Empty() ? Path() : folder / kMcpTokenFile, _handover ? StringView(_handover->token) : StringView());
        if (!folder.Empty()) {
            settings.journal.folder = String((folder / kMcpJournalFolder).View());
        }
        auto server = MakeUnique<McpServer>(CoreManager::GetControlService(), std::move(*table), std::move(settings));
        if (_handover) {
            server->RestoreClients(*_handover);  // before the port is open, so that the first request of such a client is admitted
        }

        auto started = server->Start(port.value_or(kDefaultMcpPort));
        if (!started && !port) {
            started = server->Start(0);  // another program, or another editor, holds the default one
        }
        if (!started) {
            LOG_ERROR("MCP: {}", started.error().message);
            return false;
        }
        _mcpServer = std::move(server);
        _handover.reset();  // a server started after a Stop MCP admits none of them
        McpConnectHost::GetInstance().SetServer(_mcpServer.get());
        CoreManager::GetControlService().SetMcpStatus({.listening = true, .port = *started});
        LOG_INFO("MCP: listening on http://127.0.0.1:{}/mcp", *started);
        return true;
    }

    void Application::OnStartMcpServerRequest() {
        if (_mcpServer) {
            return;
        }
        if (CoreManager::GetWidgetManager().GetMode() != RunMode::Editor) {
            LOG_WARNING("MCP: not started, the Play run mode has no editor to serve");
            return;
        }
        StartMcpServer(std::nullopt);
    }

    void Application::StopMcpServer() {
        if (!_mcpServer) {
            return;
        }
        McpConnectHost::GetInstance().SetServer(nullptr);
        _mcpServer.reset();
        CoreManager::GetControlService().SetMcpStatus({});
    }

    void Application::OnStopMcpServerRequest() {
        if (!_mcpServer) {
            return;
        }
        StopMcpServer();
        LOG_INFO("MCP: stopped");
    }

    void Application::AutostartMcp() {
        const Path folder = EditorUserDirectory();
        if (folder.Empty()) {
            return;
        }
        EditorSettings settings(folder);
        settings.Load();
        if (settings.GetPreferences().autostartMcp) {
            // A failure to listen is in the log already: the editor is no worse off without the server
            StartMcpServer(std::nullopt);
        }
    }
#endif

    void Application::Cleanup() {
#if BE_WITH_REMOTE_CONTROL && BE_WITH_EDITOR
        // Its connections wait for the main thread: it stops before ControlService::Shutdown (OnApplicationDeinit)
        StopMcpServer();
#endif
#if BE_WITH_REMOTE_CONTROL
        // The transport stops before ControlService::Shutdown (OnApplicationDeinit), as Control/CLAUDE.md asks
        if (_controlServer) {
            _controlServer->Flush(kControlFlushLimit);  // the call that asked to quit has its answer queued
            _controlServer->Stop();
            _controlServer.reset();
            CoreManager::GetControlService().SetServerStatus({});
        }
#endif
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
        relaunch.startFolder = _startFolder;
        if (!projectFolder.empty()) {
            relaunch.projectFolder = String(projectFolder.data(), projectFolder.size());
        }
        Vector<EnvironmentVariable> environment;
#if BE_WITH_REMOTE_CONTROL
        if (_controlServer) {
            if (_controlFromStart) {
                relaunch.controlPort = _controlServer->GetPort();
            }
            _controlServer->Flush(kControlFlushLimit);
        }
        const uint16_t controlPort = _controlServer ? _controlServer->GetPort() : uint16_t{0};
        if (_mcpServer) {
            relaunch.mcpPort = _mcpServer->GetPort();
            environment.push_back({String(kMcpHandoverVariable.data(), kMcpHandoverVariable.size()), MakeMcpHandoverText(_mcpServer->ExportHandover())});
        }
        // Stopped before the new program binds the ports. The objects stay: a start that fails takes them up again, with their tokens
        if (_controlServer) {
            _controlServer->Stop();
        }
        if (_mcpServer) {
            _mcpServer->Stop();
        }
#endif
        Vector<String> command{*program};
        for (String& argument : MakeRelaunchArguments({_arguments.data(), _arguments.size()}, relaunch)) {
            command.push_back(std::move(argument));
        }
        const auto started = StartDetachedProgramWith({command.data(), command.size()}, {environment.data(), environment.size()});
#if BE_WITH_REMOTE_CONTROL
        if (!started) {
            if (_controlServer && !_controlServer->Start(controlPort)) {
                LOG_ERROR("Control API: not listening on port {} again", controlPort);
                _controlServer.reset();
                CoreManager::GetControlService().SetServerStatus({});
            }
            if (_mcpServer && !_mcpServer->Start(*relaunch.mcpPort)) {
                LOG_ERROR("MCP: not listening on port {} again", *relaunch.mcpPort);
                StopMcpServer();
            }
        }
#endif
        return started;
#else
        static_cast<void>(projectFolder);
        return std::unexpected(String("only an editor restarts itself"));
#endif
    }

}  // namespace BECore
