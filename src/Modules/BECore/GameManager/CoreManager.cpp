#include "CoreManager.h"

#include <BECore/Animation/TweenManager.h>
#include <BECore/Application/CommandLine.h>
#include <BECore/Application/RunMode.h>
#include <BECore/Assert/AssertHandlers.h>
#include <BECore/Assert/CRTDebugHook.h>
#include <BECore/Audio/AudioControl.h>
#include <BECore/Audio/AudioManager.h>
#include <BECore/Clipboard/Clipboard.h>
#include <BECore/Clipboard/ClipboardControl.h>
#include <BECore/Config/ConfigFactory.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ConfigNames.h>
#include <BECore/Control/ControlBuiltins.h>
#include <BECore/Control/ControlJobsControl.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/PlayControl.h>
#include <BECore/Device/Device.h>
#include <BECore/Edit/DrawWriteLedger.h>
#include <BECore/Edit/NodeFileSync.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/FileWatchControl.h>
#include <BECore/FileSystem/FileWatcher.h>
#include <BECore/FileSystem/PlatformFileWatchBackend.h>
#include <BECore/FileSystem/RemoteContent.h>
#include <BECore/Input/ActionsLibrary.h>
#include <BECore/Input/CursorCapture.h>
#include <BECore/Input/ImGuiInputControl.h>
#include <BECore/Input/InputControl.h>
#include <BECore/Input/InputMap.h>
#include <BECore/Input/InputMapControl.h>
#include <BECore/Input/InputSequenceControl.h>
#include <BECore/Input/UIInput.h>
#include <BECore/Lifecycle/AppLifecycle.h>
#include <BECore/Logger/LoggerManager.h>
#include <BECore/Logger/OutputSink.h>
#include <BECore/MainWindow/IMainWindow.h>
#include <BECore/MainWindow/MainWindowManager.h>
#include <BECore/Memory/MemTag.h>
#include <BECore/Model/ModelHotReload.h>
#include <BECore/PoolString/PoolStringMonitor.h>
#include <BECore/PoolString/PoolStringsControl.h>
#include <BECore/Profiler/FrameStats/FrameStatsCollector.h>
#include <BECore/Profiler/ProfilerControl.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/Material/MaterialDocumentSource.h>
#include <BECore/Renderer/Render3D/RenderQuality.h>
#include <BECore/Renderer/Render3D/RenderQualityControl.h>
#include <BECore/Renderer/Render3D/ShaderReplacementCheck.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Renderer/Shader/ShaderCache.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <BECore/Renderer/Shader/ShaderReloader.h>
#include <BECore/Resource/AssetControl.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Resource/TextureHotReload.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/Save/ScriptStore.h>
#include <BECore/Scenario/EngineScenarioHost.h>
#include <BECore/Scenario/ScenarioControl.h>
#include <BECore/Scene/NodeFileDocumentSource.h>
#include <BECore/Scene/NodeFileImages.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneControlComponents.h>
#include <BECore/Scene/SceneControlFind.h>
#include <BECore/Scene/SceneControlGroup.h>
#include <BECore/Scene/SceneControlImport.h>
#include <BECore/Scene/SceneControlLists.h>
#include <BECore/Scene/SceneControlPut.h>
#include <BECore/Scene/SceneControlSnapshot.h>
#include <BECore/Scene/SceneControlStructure.h>
#include <BECore/Scene/SceneControlUndo.h>
#include <BECore/Scene/SceneDocumentSource.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNodeControl.h>
#include <BECore/Scene/ScenePickControl.h>
#include <BECore/Scene/SceneSaveControl.h>
#include <BECore/Scene/Spatial/FrameCostControl.h>
#include <BECore/Scene/Spatial/SceneClickControl.h>
#include <BECore/Telemetry/Telemetry.h>
#include <BECore/Tests/TestManager.h>
#include <BECore/Text/FontAtlasLibrary.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/Time/FrameWake.h>
#include <BECore/Time/PlayPause.h>
#include <BECore/Time/Time.h>
#include <BECore/Tutorial/TutorialControl.h>
#include <BECore/Tutorial/TutorialHub.h>
#include <BECore/UI/UIBoxTextureCache.h>
#include <BECore/UI/UIChartData.h>
#include <BECore/UI/UIControl.h>
#include <BECore/UI/UIDocumentHotReload.h>
#include <BECore/UI/UIEnvironment.h>
#include <BECore/UI/UIFileDocumentSource.h>
#include <BECore/UI/UIStrings.h>
#include <BECore/UI/UIThemes.h>
#include <BECore/UI/UIVars.h>
#include <BECore/UI/UIWindows.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <BECore/Widgets/ContentValidateControl.h>
#include <BECore/Widgets/DocumentControl.h>
#include <BECore/Widgets/EditorDocumentRows.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <BECore/Widgets/EditorStateControl.h>
#include <BECore/Widgets/WidgetManager.h>
#include <BECore/Widgets/XmlShapeDocumentSource.h>
#include <Events/EventsProviderManager.h>
#include <Events/EventsQueueRegistry.h>
#include <TaskSystem/TaskManager.h>

namespace BECore {

    namespace {

        /// Longest wait of an idle cycle: how late the window events and the requests of a client are looked at
        constexpr std::chrono::milliseconds kIdleWait{8};

        /// The saver of a source of `editor_state` whose rows are the open documents of @p source
        [[nodiscard]] EditorDocuments::Saver SaverOf(ContentDocumentSource& source) {
            return [&source](StringView id) {
                ContentDocument* const document = source.Find(id);
                if (document == nullptr) {
                    return;
                }
                if (const auto saved = document->Save(); !saved) {
                    LOG_WARNING("Editor: {} not saved: {}", id, saved.error().message);
                }
            };
        }

#if !PLATFORM_WEB
        /// @p wait, or the @p seconds in which a service wants the loop back, if that is sooner
        [[nodiscard]] std::chrono::steady_clock::duration AtMost(std::chrono::steady_clock::duration wait, double seconds) {
            return std::min(wait, std::chrono::ceil<std::chrono::steady_clock::duration>(std::chrono::duration<double>(seconds)));
        }
#endif

    }  // namespace

    CoreManager::CoreManager()
        : _frameDemand(MakeUnique<FrameDemand>()),  //
          _commandLine(MakeUnique<CommandLine>()), _fileSystem(MakeUnique<FileSystem>()), _remoteContent(MakeUnique<RemoteContent>()), _fileWatcher(MakeUnique<FileWatcher>(*_fileSystem)),
          _editorDocuments(MakeUnique<EditorDocuments>()), _contentDocuments(MakeUnique<ContentDocuments>()), _sceneEditHistory(MakeUnique<SceneEditHistory>()),
          _playSession(MakeUnique<PlaySession>()), _nodeFileImages(MakeUnique<NodeFileImages>(*_fileSystem)), _nodeFileSync(MakeUnique<NodeFileSync>(*_nodeFileImages)),
          _configManager(MakeUnique<ConfigManager>()), _testManager(MakeUnique<TestManager>()), _resourceManager(MakeUnique<ResourceManager>()),
          _modelHotReload(MakeUnique<ModelHotReload>(*_fileSystem, *_resourceManager, [] { return GetWidgetManager().GetMode() == RunMode::Editor; })),
          _textureHotReload(MakeUnique<TextureHotReload>(*_fileSystem, *_resourceManager)), _uiDocumentHotReload(MakeUnique<UIDocumentHotReload>(*_fileSystem, *_resourceManager)),
          _widgetManager(MakeUnique<WidgetManager>()), _eventsProviderManager(MakeUnique<EventsProviderManager>()), _clipboard(MakeUnique<Clipboard>()), _audioManager(MakeUnique<AudioManager>()),
          _mainWindowManager(MakeUnique<MainWindowManager>()), _rendererManager(MakeUnique<RendererManager>()), _renderQuality(MakeUnique<RenderQuality>()), _uiInput(MakeUnique<UIInput>()),
          _uiEnvironment(MakeUnique<UIEnvironment>()), _uiVars(MakeUnique<UIVars>()), _uiChartData(MakeUnique<UIChartData>()), _uiWindows(MakeUnique<UIWindows>()), _uiStrings(MakeUnique<UIStrings>()),
          _uiThemes(MakeUnique<UIThemes>()), _tutorials(MakeUnique<TutorialHub>()), _actionsLibrary(MakeUnique<ActionsLibrary>()), _inputMap(MakeUnique<InputMap>()),
          _cursorCapture(MakeUnique<CursorCapture>()), _drawWriteLedger(MakeUnique<DrawWriteLedger>()), _shaderCache(MakeUnique<ShaderCache>()), _shaderLibrary(MakeUnique<ShaderLibrary>()),
          _shaderReloader(MakeUnique<ShaderReloader>(*_shaderLibrary, &FindShaderReplacementRefusal)), _textureLibrary(MakeUnique<TextureLibrary>()), _fontAtlasLibrary(MakeUnique<FontAtlasLibrary>()),
          _uiBoxTextureCache(MakeUnique<UIBoxTextureCache>()), _time(MakeUnique<Time>()), _pause(MakeUnique<PlayPause>()), _telemetry(MakeUnique<Telemetry>()), _lifecycle(MakeUnique<AppLifecycle>()),
          _device(MakeUnique<Device>()), _tweenManager(MakeUnique<TweenManager>(*_frameDemand)), _frameStats(MakeUnique<FrameStatsCollector>()),
          _poolStringMonitor(MakeUnique<PoolStringMonitor>(Details::GetProcessPoolStorage())), _controlService(MakeUnique<ControlService>()), _scriptStore(MakeUnique<ScriptStore>()) {}

    CoreManager::~CoreManager() = default;

    const IntrusivePtr<IRenderer>& CoreManager::GetRenderer() {
        return GetInstance()._rendererManager->GetRenderer();
    }

    const IntrusivePtr<IMainWindow>& CoreManager::GetMainWindow() {
        return GetInstance()._mainWindowManager->GetMainWindow();
    }

    TaskManager& CoreManager::GetTaskManager() {
        return TaskManager::GetInstance();
    }

    void CoreManager::OnApplicationPreInit(PassKey<Application>) {
        BE_PROFILE_SCOPE("CoreManager::OnApplicationPreInit");
        InitializeCoreServices();
        _testManager->RunAllTests();
    }

    void CoreManager::OnCookInit(PassKey<Application>) {
        _fileSystem->Initialize();
        TaskManager::GetInstance().Initialize(PassKey<CoreManager>{});
    }

    void CoreManager::OnCookDeinit(PassKey<Application>) {
        TaskManager::GetInstance().Shutdown(PassKey<CoreManager>{});
    }

    void CoreManager::OnTestEnvironmentInit(PassKey<Tests::EngineEnvironment>) {
        InitializeCoreServices();

        // A failed assert has to be reported by the test runner, not trap the whole test process
        if (auto* debugBreak = _assertHandlerManager->GetHandler<DebugBreakHandler>()) {
            debugBreak->SetEnabled(false);
        }
    }

    void CoreManager::OnTestEnvironmentDeinit(PassKey<Tests::EngineEnvironment>) {
        _lifecycle->Reset();    // its Back handlers may point into a test's objects
        _playSession->Reset();  // a state a test left behind, its host among it
        _telemetry->Close();    // a test that opened it gave it a folder of its own
        _audioManager->Shutdown();
        _tweenManager->Clear();  // no callbacks: what they point at may be gone
        _frameDemand->Reset();
        _controlService->Shutdown();
        _configManager->StopWatching();
        _nodeFileSync->StopWatching();
        _modelHotReload->StopWatching();
        _textureHotReload->StopWatching();
        _uiDocumentHotReload->StopWatching();
        _materialDocuments->StopWatching();
        _shaderReloader->Stop();  // waits for a compile that runs, so before the task system goes
        _fileWatcher->Stop();
        TaskManager::GetInstance().Shutdown(PassKey<CoreManager>{});
    }

    void CoreManager::SetSceneManagerForTest(IntrusivePtr<SceneManager> manager, PassKey<Tests::EngineEnvironment>) {
        _sceneManager = std::move(manager);
    }

    UniquePtr<ConfigManager> CoreManager::SwapConfigManagerForTest(UniquePtr<ConfigManager> manager, PassKey<Tests::EngineEnvironment>) {
        std::swap(_configManager, manager);
        return manager;
    }

    UniquePtr<ScriptStore> CoreManager::SwapScriptStoreForTest(UniquePtr<ScriptStore> store, PassKey<Tests::EngineEnvironment>) {
        std::swap(_scriptStore, store);
        return store;
    }

    UniquePtr<RemoteContent> CoreManager::SwapRemoteContentForTest(UniquePtr<RemoteContent> content, PassKey<Tests::EngineEnvironment>) {
        std::swap(_remoteContent, content);
        return content;
    }

    void CoreManager::UpdateGameForTest(FrameKind kind, PassKey<Tests::EngineEnvironment>) {
        UpdateGame(kind);
    }

    void CoreManager::InitializeCoreServices() {
        // Install CRT debug hooks as early as possible
        InstallCRTDebugHooks();

        {
            // The logger and the assert handlers are built from the config these loads read: until then this sink
            // and handler cover them, and the end of the scope drops them for the configured ones to take over
            auto tempSink = New<BECore::OutputSink>();
            tempSink->Initialize();
            auto stackTraceHandler = New<BECore::StackTraceHandler>();
            stackTraceHandler->Initialize();

            _remoteContent->Initialize();  // first: the folders it makes have to be there for the mounts
            _fileSystem->Initialize();
            TaskManager::GetInstance().Initialize(PassKey<CoreManager>{});
            _configManager->Initialize();
        }

        _loggerManager = MakeFromConfig<LoggerManager>(ConfigNames::logger.View());
        _loggerManager->Initialize();

        _assertHandlerManager = MakeFromConfig<AssertHandlerManager>(ConfigNames::assertHandlers.View());
        _assertHandlerManager->Initialize();

        // Only an index: a shader is compiled by the first Resolve of it (Renderer/Shader/CLAUDE.md, "ShaderLibrary")
        _shaderCache = MakeUnique<ShaderCache>(ShaderCache::DefaultFolder());
        Vector<String> shaderFindings;
        _shaderLibrary->IndexForRun(*_fileSystem, _shaderCache.get(), shaderFindings);
        for (const String& finding : shaderFindings) {
            LOG_ERROR("Shader library: {}", finding);
        }
        _resourceManager->Initialize();
        _textureLibrary->Initialize();
        _textureLibrary->FollowConfig();
        _fontAtlasLibrary->Initialize();
        _uiEnvironment->Initialize();
        _uiStrings->Initialize();
        _uiThemes->Initialize();
        _inputMap->Reload();
        _audioManager->Initialize();
        _renderQuality->Initialize();

        _controlService->SetPause(_pause.get());
        RegisterControlBuiltins(*_controlService);
        RegisterUIControl(*_controlService);
        const auto activeScene = [] {
            SceneManager* scenes = FindSceneManager();
            return scenes != nullptr ? scenes->GetActiveScene() : nullptr;
        };
        // A client's new names are content only in the editor; a game keeps the pool closed to it
        const auto authoring = [] { return GetWidgetManager().GetMode() == RunMode::Editor; };
        RegisterSceneControl(*_controlService, activeScene, authoring, _sceneEditHistory.get());
        RegisterSceneFindControl(*_controlService, activeScene);
        RegisterSceneNodeControl(*_controlService, activeScene, _sceneEditHistory.get());
        RegisterSceneSnapshotControl(*_controlService, activeScene);
        RegisterScenePutControl(*_controlService, activeScene, authoring, *_sceneEditHistory);
        RegisterSceneStructureControl(*_controlService, activeScene, authoring, *_sceneEditHistory);
        RegisterSceneComponentsControl(*_controlService, activeScene, *_sceneEditHistory);
        RegisterSceneListsControl(*_controlService, activeScene, *_sceneEditHistory, authoring);
        RegisterSceneImportControl(*_controlService, activeScene, authoring, *_sceneEditHistory, *_fileSystem);
        const auto editorRuns = [] { return GetWidgetManager().GetMode() == RunMode::Editor; };
        RegisterSceneUndoControl(*_controlService, activeScene, *_sceneEditHistory, {_contentDocuments.get(), _editorDocuments.get(), editorRuns});
        RegisterSceneGroupControl(*_controlService, activeScene, *_sceneEditHistory);
        // The editor draws the scene into the viewport's target, so only the Play mode shows it on the screen
        RegisterScenePickControl(*_controlService, activeScene, [] { return GetWidgetManager().GetMode() == RunMode::Play; });
        RegisterSceneClickControl(*_controlService, activeScene);
        RegisterSceneSaveControl(
            *_controlService, activeScene, [] { return &GetConfigManager(); },
            [](Scene& scene) { return CountSceneProblems(scene, &GetConfigManager(), &GetTextureLibrary(), &GetFontAtlasLibrary().GetSettings()); });
        const auto listScenes = [] {
            const SceneManager* const manager = FindSceneManager();
            return manager != nullptr ? manager->GetScenes() : Span<const IntrusivePtr<Scene>>();
        };
        RegisterContentValidateControl(*_controlService, {activeScene, [] { return &GetConfigManager(); }, [] { return &GetTextureLibrary(); }, _contentDocuments.get(), _editorDocuments.get(),
                                                          editorRuns, listScenes, [] { return &GetFontAtlasLibrary().GetSettings(); }});
        RegisterInputControl(*_controlService);
        RegisterInputMapControl(*_controlService, *_inputMap);
        RegisterInputSequenceControl(*_controlService, *_inputMap);
        RegisterImGuiInputControl(*_controlService);
        RegisterProfilerControl(*_controlService);
        RegisterPoolStringsControl(*_controlService, *_poolStringMonitor);
        RegisterClipboardControl(*_controlService);
        RegisterJobsControl(*_controlService);
        RegisterAudioControl(*_controlService, *_audioManager);
        RegisterRenderQualityControl(*_controlService, *_renderQuality);
        RegisterFrameCostControl(*_controlService, activeScene, *_renderQuality, *_frameStats);
        RegisterAssetControl(*_controlService, *_resourceManager);
        RegisterTutorialControl(*_controlService, *_tutorials);
        RegisterFileWatchControl(*_controlService, *_fileWatcher);
        RegisterEditorStateControl(*_controlService, *_editorDocuments);
        RegisterDocumentControl(*_controlService, *_contentDocuments, *_editorDocuments, editorRuns);
        _sceneDocuments = MakeUnique<SceneDocumentSource>(activeScene, authoring, *_sceneEditHistory, [] { return &GetConfigManager(); }, *_controlService, listScenes);
        _sceneDocumentsHandle = MakeUnique<ContentDocumentsHandle>(_contentDocuments->Add(*_sceneDocuments));
        // Before the node files: a material under config/ that does not read would look like a broken node file to them
        _materialDocuments = MakeUnique<MaterialDocumentSource>(*_fileSystem, *_shaderLibrary, *_resourceManager);
        _materialDocumentsHandle = MakeUnique<ContentDocumentsHandle>(_contentDocuments->Add(*_materialDocuments));
        _materialRowsHandle = MakeUnique<EditorDocumentsHandle>(
            _editorDocuments->Add([source = _materialDocuments.get()](Vector<EditorDocumentState>& out) { source->AppendUnsaved(out); }, SaverOf(*_materialDocuments)));
        _nodeFileDocuments = MakeUnique<NodeFileDocumentSource>(*_fileSystem, [] { return &GetConfigManager(); }, activeScene);
        _nodeFileDocumentsHandle = MakeUnique<ContentDocumentsHandle>(_contentDocuments->Add(*_nodeFileDocuments));
        // No panel holds these documents, so their unsaved edits reach editor_state from here
        _nodeFileRowsHandle = MakeUnique<EditorDocumentsHandle>(
            _editorDocuments->Add([source = _nodeFileDocuments.get()](Vector<EditorDocumentState>& out) { source->AppendUnsaved(out); }, SaverOf(*_nodeFileDocuments)));
        _uiFileDocuments = MakeUnique<UIFileDocumentSource>(*_fileSystem, *_resourceManager, activeScene);
        _uiFileDocumentsHandle = MakeUnique<ContentDocumentsHandle>(_contentDocuments->Add(*_uiFileDocuments));
        _uiFileRowsHandle =
            MakeUnique<EditorDocumentsHandle>(_editorDocuments->Add([source = _uiFileDocuments.get()](Vector<EditorDocumentState>& out) { source->AppendUnsaved(out); }, SaverOf(*_uiFileDocuments)));
        // Ahead of the Config Editor's source, which leaves the files of the shape registry to this one
        _xmlShapeDocuments = MakeUnique<XmlShapeDocumentSource>(*_fileSystem, XmlShapeRegistry::GetInstance(), [] { return &GetConfigManager(); });
        _xmlShapeDocumentsHandle = MakeUnique<ContentDocumentsHandle>(_contentDocuments->Add(*_xmlShapeDocuments));
        _xmlShapeRowsHandle = MakeUnique<EditorDocumentsHandle>(
            _editorDocuments->Add([source = _xmlShapeDocuments.get()](Vector<EditorDocumentState>& out) { source->AppendUnsaved(out); }, SaverOf(*_xmlShapeDocuments)));
        RegisterPlayControl(*_controlService, *_playSession, *_time, [] { return GetWidgetManager().GetMode(); }, [this] { return CollectUnsavedAppDocuments(*_editorDocuments); });
        _scenarioHost = MakeUnique<EngineScenarioHost>([] { return GetWidgetManager().GetMode(); });
        _scenarios = MakeUnique<ScenarioControl>(*_controlService, *_scenarioHost, *_fileSystem);
        _scenarios->SetInputDoors(*_uiInput, *_inputMap);
    }

    void CoreManager::OnApplicationInit(PassKey<Application>, RunMode requested) {
        BE_PROFILE_SCOPE("CoreManager::OnApplicationInit");
        _widgetManager->CreateRequestedWidgets(requested);
        // SceneConfig with its node files. A build that edits reads them through the images, which then hold what the scenes were made from
        _sceneManager = kEditorBuilt ? LoadSceneManagerFromConfig(*_configManager, *_nodeFileImages) : LoadSceneManagerFromConfig();
        _sceneManager->Initialize();
    }

    void CoreManager::StartFileWatching(PassKey<Application>, bool enabled) {
        if (enabled) {
            _fileWatcher->Start(MakePlatformFileWatchBackend());
            _configManager->StartWatching(*_fileWatcher);
            _nodeFileSync->StartWatching(*_fileWatcher);
            _modelHotReload->StartWatching(*_fileWatcher);
            _textureHotReload->StartWatching(*_fileWatcher);
            _uiDocumentHotReload->StartWatching(*_fileWatcher);
            _materialDocuments->StartWatching(*_fileWatcher);
            _shaderReloader->StartWatching(*_fileWatcher);
        }
    }

    void CoreManager::UpdateFileConsumers() {
        const bool delivered = _fileWatcher->Update();
        // After the watcher: the changes it delivered just now start their compile in the same frame
        if (_shaderReloader->Update() || delivered) {
            _frameDemand->Request();  // what a callback or a new shader changed may take another frame to show
        }
    }

    void CoreManager::OnGameCycle(PassKey<Application>, FrameKind kind) {
        BE_PROFILE_SCOPE("Game cycle");
        _poolStringMonitor->BeginFrame(_frameStats->GetOpenFrameNumber());
        {
            // Update: input, commands, tasks, tweens and the logic (FrameStage::Update; the scene's part is SceneUpdate)
            const FrameStatsCollector::StageScope update(*_frameStats, FrameStage::Update);
            {
                BE_PROFILE_SCOPE("Input");
                _eventsProviderManager->ProcessEvents();
                _clipboard->Update();  // the answers of the reads and the pastes of the page, after the input that asked for them
                _uiInput->GetTextInput().Update();
                UpdateFileConsumers();
            }
            _scenarios->BeforeDrain();
            _controlService->Drain();  // commands of the control API see this frame's input and run before the tasks and the logic
            _scenarios->AfterDrain();
            _playSession->ApplyRequests(_widgetManager->GetMode());  // here no scene updates or draws and no widget is inside a call
            _nodeFileSync->Update();                                 // and neither here, after a Stop too
            _resourceManager->Update();                              // in every frame kind, before the logic reads what a background load delivered
            _remoteContent->Update(_resourceManager->GetPendingCount() == 0);
            UpdateGame(kind);
            {
                // Every kind of frame: a paused game keeps its music fed (a held frame has a frame time of 0, so the fades stand still)
                BE_PROFILE_SCOPE("Audio");
                _audioManager->Update(_time->GetDeltaTime());
            }
        }
        // Render: the widgets (Editor: ViewportWidget draws the scene in its update), queued events, the screen draws and ImGui
        const FrameStatsCollector::StageScope render(*_frameStats, FrameStage::Render);
        {
            BE_PROFILE_SCOPE("Widgets update");
            _widgetManager->UpdateAll();  // clear, build the ImGui frame (Editor: ViewportWidget draws the scene)
        }
        {
            BE_PROFILE_SCOPE("Queued events");
            EventsQueueRegistry::UpdateAll();
        }
        {
            BE_PROFILE_SCOPE("Draw screen");
            _widgetManager->DrawScreenAll();  // Play: SceneRenderWidget draws the scene into the back buffer
        }
        {
            BE_PROFILE_SCOPE("Draw widgets");
            _widgetManager->DrawAll();  // ImGui::Render; the present follows in Application (RenderPresentEvent)
        }
        _scriptStore->Flush(WriteDurability::Flushed);  // no disk sync in a frame
        _poolStringMonitor->EndFrame();
    }

    void CoreManager::UpdateGame(FrameKind kind) {
        if (_playSession->IsEditing()) {
            // No game runs, but what the editor loads finishes through tasks, in a pause too
            BE_PROFILE_SCOPE("Tasks");
            TaskManager::GetInstance().Update(PassKey<CoreManager>{});
            return;
        }
        if (kind == FrameKind::Held) {
            return;  // a paused game: a task that finished on a worker reaches the game with the next game frame
        }
        // Here and not with the input stage, so what was added during a pause or in the render stage reaches one game frame whole
        _inputMap->LatchMouseMovement();
        // The game clock of the delayed tasks gets the same frame delta as the tweens below (the clamp and the manual clock apply)
        TaskManager::GetInstance().AdvanceGameTime(PassKey<CoreManager>{}, _time->GetDeltaTime());
        {
            BE_PROFILE_SCOPE("Tasks");
            TaskManager::GetInstance().Update(PassKey<CoreManager>{});
        }
        // Values are set before the logic of the frame reads them. The frame time is clamped to Time::kMaxFrameTime, so a pause does not finish every tween at once;
        // the manual clock gives the same ticks, and OnIdleCycle runs no frame and advances nothing
        {
            BE_PROFILE_SCOPE("Tweens");
            _tweenManager->Advance(_time->GetDeltaTime());
        }
        {
            BE_PROFILE_SCOPE("Scene update");
            BE_MEM_TAG(App);
            const FrameStatsCollector::StageScope sceneUpdate(*_frameStats, FrameStage::SceneUpdate);
            _sceneManager->UpdateAll();  // game logic before UI
        }
    }

    void CoreManager::OnIdleCycle(PassKey<Application>) {
        _eventsProviderManager->ProcessEvents();  // the window keeps answering and a close still quits
        UpdateFileConsumers();                    // a native backend posts from its own thread: without a take the queue would grow while the clock stands still
        _scenarios->BeforeDrain();
        _controlService->Drain();
        _scenarios->AfterDrain();
        _nodeFileSync->Update();
        _audioManager->Update(0.0f);  // the manual clock between steps: the music is still fed, its fades wait for game time
        _scriptStore->Flush(WriteDurability::Flushed);
#if !PLATFORM_WEB
        // Not in a page: it posts its requests from this very thread, so a wait could not be woken and would only hold the page up
        if (!_controlService->IsStepDue()) {
            _controlService->WaitForRequests(kIdleWait);
        }
#endif
    }

    FramePlan CoreManager::PlanFrame(std::chrono::steady_clock::time_point now) {
        if (_frameDemand->GetParams().mode == FramePacingMode::Always) {
            return {};
        }
        // No frame of a paused or edited game advances a tween (UpdateGame), so none may be asked for it
        _tweenManager->SetTimeStopped(_playSession->IsEditing() || _pause->IsPaused());
        if (_controlService->IsManualClock()) {
            _frameDemand->NoteInput(now);  // a step must not depend on how long its client waited: wall time holds no decoration here
        }
        return _frameDemand->Plan(now, GatherFrameSources());
    }

    FrameSources CoreManager::GatherFrameSources() const {
        const bool editing = _playSession->IsEditing();
        const bool paused = _pause->IsPaused();
        // UpdateGame runs the tasks while the scenes are edited and in no held frame. What no frame would run must not ask for one, or a paused game never sleeps
        const bool tasksRun = editing || !paused;
        const TaskManager& tasks = TaskManager::GetInstance();
        IFrameWaiter* const waiter = FrameWake::GetWaiter();

        FrameSources sources;
        sources.eventsPending = waiter != nullptr && waiter->HasPending();
        sources.workPending = _pause->IsStepDue() || _controlService->HasQueuedRequests() || _clipboard->HasPending() || (tasksRun && tasks.HasQueuedWork());
        // A fade moves by the frame time, of which a paused game has none
        sources.gamePaused = editing || paused;
        // A game that polls a held input moves with no event to wake the loop
        sources.fullRate = _controlService->HasPendingCall() || (!paused && _audioManager->IsFadingMusic()) || (!sources.gamePaused && _inputMap->IsAnyHeld());
        if (tasksRun) {
            sources.wallDeadline = tasks.GetNextWallDeadline();
        }
        sources.gameSecondsLeft = tasks.GetGameSecondsToNextDelay();
        sources.gameTime = _time->GetTotalTime();
        sources.timeScale = _time->GetTimeScale();
        return sources;
    }

    void CoreManager::RunSleepCycle(const FramePlan& plan, FunctionRef<std::chrono::steady_clock::time_point()> clock) {
#if !PLATFORM_WEB
        // Never in a page: its events and answers arrive on this very thread, which a wait would hold.
        // The services below need the loop back without needing a frame
        std::chrono::steady_clock::duration wait = plan.wait;
        if (_audioManager->IsStreamingMusic()) {
            wait = AtMost(wait, kMusicFeedIntervalSeconds);
        }
        if (const double tick = _fileWatcher->GetTickInterval(); tick > 0.0) {
            wait = AtMost(wait, tick);
        }
        if (const Optional<double> settled = _fileWatcher->GetSecondsToNextDelivery()) {
            wait = AtMost(wait, *settled);
        }
        FrameWake::Wait(wait);
#endif
        // What was waited, here or in the animation frames a page skipped, is no part of the next frame's time
        _frameStats->LoopWaited();
        BE_PROFILE_LOOP_WAITED();
        if (plan.kind == FramePlanKind::Sleep) {
            const double awaited = _time->SkipWait(clock(), plan.awaitedGameSeconds);
            TaskManager::GetInstance().AdvanceGameTime(PassKey<CoreManager>{}, awaited);
        }
        UpdateFileConsumers();
        _audioManager->Update(0.0f);
    }

    CoreManager::ShownState CoreManager::GetShownState() const {
        const SceneManager* scenes = _sceneManager.Get();
        return {.strings = _uiStrings->GetVersion(),
                .themes = _uiThemes->GetVersion(),
                .vars = _uiVars->GetVersion(),
                .charts = _uiChartData->GetVersion(),
                .windows = _uiWindows->GetVersion(),
                .scene = scenes != nullptr ? scenes->GetActiveScene() : nullptr};
    }

    void CoreManager::BeginDemandedFrame(std::chrono::steady_clock::time_point now) {
        _frameDemand->BeginFrame(now);
        _shownAtFrameStart = GetShownState();
    }

    void CoreManager::EndDemandedFrame() {
        if (GetShownState() != _shownAtFrameStart) {
            _frameDemand->Request();
        }
        _frameDemand->EndFrame();
    }

    void CoreManager::OnApplicationDeinit(PassKey<Application>) {
        BE_PROFILE_SCOPE("CoreManager::OnApplicationDeinit");
        _tweenManager->Clear();     // no callbacks: the scenes and what the setters point at may be going away
        _drawWriteLedger->Clear();  // it holds elements of canvases
        _audioManager->Shutdown();  // a backend still open here (none closed it at the clean-up) is closed before the task system goes
        _scriptStore->Flush(WriteDurability::Synced);
        _controlService->Shutdown();
        _configManager->StopWatching();
        _nodeFileSync->StopWatching();
        _modelHotReload->StopWatching();
        _textureHotReload->StopWatching();
        _uiDocumentHotReload->StopWatching();
        _materialDocuments->StopWatching();
        _shaderReloader->Stop();  // waits for a compile that runs, so before the task system goes
        _fileWatcher->Stop();
        TaskManager::GetInstance().Shutdown(PassKey<CoreManager>{});
    }

}  // namespace BECore
