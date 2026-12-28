#pragma once

#include <BECore/Application/RunMode.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Time/FrameKind.h>
#include <BECore/Types/Containers.h>
#include <BECore/Utils/FunctionRef.h>
#include <BECore/Utils/PassKey.h>
#include <BECore/Utils/Singleton.h>
#include <chrono>
#include <cstdint>

namespace BECore {

    class ActionsLibrary;
    class Application;
    class AssertHandlerManager;
    class AudioManager;
    class Clipboard;
    class CommandLine;
    class ConfigManager;
    class ContentDocuments;
    class ContentDocumentsHandle;
    class ControlService;
    class CursorCapture;
    class DrawWriteLedger;
    class EventsProviderManager;
    class FileSystem;
    class EditorDocuments;
    class EditorDocumentsHandle;
    class FileWatcher;
    class FontAtlasLibrary;
    class FrameDemand;
    struct FramePlan;
    struct FrameSources;
    class FrameStatsCollector;
    class InputMap;
    class PlayPause;
    class AppLifecycle;
    class Device;
    class IMainWindow;
    class IRenderer;
    class LoggerManager;
    class MainWindowManager;
    class PlaySession;
    class PoolStringMonitor;
    class RemoteContent;
    class RenderQuality;
    class RendererManager;
    class EngineScenarioHost;
    class ScenarioControl;
    class ResourceManager;
    class Scene;
    class NodeFileDocumentSource;
    class NodeFileImages;
    class NodeFileSync;
    class ModelHotReload;
    class TextureHotReload;
    class UIDocumentHotReload;
    class SceneDocumentSource;
    class UIFileDocumentSource;
    class XmlShapeDocumentSource;
    class MaterialDocumentSource;
    class SceneEditHistory;
    class SceneManager;
    class ScriptStore;
    class ShaderCache;
    class ShaderLibrary;
    class ShaderReloader;
    class TaskManager;
    class Telemetry;
    class TestManager;
    class UIBoxTextureCache;
    class TextureLibrary;
    class Time;
    class TutorialHub;
    class TweenManager;
    class UIChartData;
    class UIEnvironment;
    class UIInput;
    class UIStrings;
    class UIThemes;
    class UIVars;
    class UIWindows;
    class WidgetManager;

    namespace Tests {
        class EngineEnvironment;
    }  // namespace Tests

    class CoreManager : public Singleton<CoreManager> {
    public:
        // Out of line: every service is held through a pointer to a type this header only declares, and dropping it needs the complete type
        CoreManager();
        ~CoreManager() override;

        static WidgetManager& GetWidgetManager() {
            return *GetInstance()._widgetManager;
        }

        static EventsProviderManager& GetEventsProviderManager() {
            return *GetInstance()._eventsProviderManager;
        }

        static MainWindowManager& GetMainWindowManager() {
            return *GetInstance()._mainWindowManager;
        }

        /// The program's arguments, stored by `Application::SetArguments`: a game reads its own flags here (`Application/CommandLine.h`)
        static CommandLine& GetCommandLine() {
            return *GetInstance()._commandLine;
        }

        static FileSystem& GetFileSystem() {
            return *GetInstance()._fileSystem;
        }

        /// The files a web page downloads when somebody needs them (`FileSystem/CLAUDE.md`, "Files a page does not carry"). Main thread only
        static RemoteContent& GetRemoteContent() {
            return *GetInstance()._remoteContent;
        }

        static ConfigManager& GetConfigManager() {
            return *GetInstance()._configManager;
        }

        static AssertHandlerManager& GetAssertHandlerManager() {
            return *GetInstance()._assertHandlerManager;
        }

        static TestManager& GetTestManager() {
            return *GetInstance()._testManager;
        }

        static LoggerManager& GetLoggerManager() {
            return *GetInstance()._loggerManager;
        }

        static ResourceManager& GetResourceManager() {
            return *GetInstance()._resourceManager;
        }

        static TaskManager& GetTaskManager();

        static const IntrusivePtr<IMainWindow>& GetMainWindow();

        static RendererManager& GetRendererManager() {
            return *GetInstance()._rendererManager;
        }

        static const IntrusivePtr<IRenderer>& GetRenderer();

        /// The quality level of the 3D picture, which limits what a scene asks for (`Renderer/Render3D/RenderQuality.h`). Main thread only
        static RenderQuality& GetRenderQuality() {
            return *GetInstance()._renderQuality;
        }

        static SceneManager& GetSceneManager() {
            return *GetInstance()._sceneManager;
        }

        /// The scene manager, or null while there is none (before the init, after the deinit, in a test that gave none)
        static SceneManager* FindSceneManager() {
            return GetInstance()._sceneManager.Get();
        }

        static TextureLibrary& GetTextureLibrary() {
            return *GetInstance()._textureLibrary;
        }

        /// The compiled shaders by name, filled lazily (`Renderer/Shader/CLAUDE.md`); a backend asks `Resolve()` of it
        static ShaderLibrary& GetShaderLibrary() {
            return *GetInstance()._shaderLibrary;
        }

        static FontAtlasLibrary& GetFontAtlasLibrary() {
            return *GetInstance()._fontAtlasLibrary;
        }

        static UIBoxTextureCache& GetUIBoxTextureCache() {
            return *GetInstance()._uiBoxTextureCache;
        }

        static Time& GetTime() {
            return *GetInstance()._time;
        }

        /// Whether the game runs, is paused or steps: the single truth for the editor, the control API and the manual clock (`Time/PlayPause.h`). Main thread only
        static PlayPause& GetPause() {
            return *GetInstance()._pause;
        }

        /// Vibration and keeping the screen on; the backend is the platform's (`Device/Device.h`). Main thread only
        static Device& GetDevice() {
            return *GetInstance()._device;
        }

        /// Background and foreground, low memory and the Back button of a phone (`Lifecycle/AppLifecycle.h`, `mobile/CLAUDE.md`). Main thread only
        static AppLifecycle& GetLifecycle() {
            return *GetInstance()._lifecycle;
        }

        /// The app's channel to its makers, which records nothing until the app opens it (`Telemetry/CLAUDE.md`). Main thread only
        static Telemetry& GetTelemetry() {
            return *GetInstance()._telemetry;
        }

        /// Who asks the main loop for its next frame, and what holds a token of that demand (`Time/CLAUDE.md`). Main thread only
        static FrameDemand& GetFrameDemand() {
            return *GetInstance()._frameDemand;
        }

        /// The tweens of the game, ticked once per frame from the frame time (`Animation/CLAUDE.md`). Main thread only
        static TweenManager& GetTweens() {
            return *GetInstance()._tweenManager;
        }

        /// The cost of the last frames: stage times, draws, allocations, named counters (Profiler/CLAUDE.md, "Frame statistics")
        static FrameStatsCollector& GetFrameStats() {
            return *GetInstance()._frameStats;
        }

        /// What each frame added to the `PoolString` pool and, while recording, which strings and from which zone (`PoolString/CLAUDE.md`, "Inspection"). Main thread only
        static PoolStringMonitor& GetPoolStringMonitor() {
            return *GetInstance()._poolStringMonitor;
        }

        static ControlService& GetControlService() {
            return *GetInstance()._controlService;
        }

        /// The playtest scenarios of the project and their runs (`Scenario/CLAUDE.md`). Main thread only
        static ScenarioControl& GetScenarios() {
            return *GetInstance()._scenarios;
        }

        /// The text clipboard: SetText, RequestText (answered from Update), RequestPaste and ClipboardEvents::PasteEvent; the backend is the platform's (`Clipboard/CLAUDE.md`). Main thread only
        static Clipboard& GetClipboard() {
            return *GetInstance()._clipboard;
        }

        /// Tells the game that a file or a folder changed on disk (`FileSystem/CLAUDE.md`, "FileWatcher"); idle until StartFileWatching(true). Main thread only
        static FileWatcher& GetFileWatcher() {
            return *GetInstance()._fileWatcher;
        }

        /// The documents the editor panels report to `editor_state` (`.claude/rules/control-editor-api.md`); empty in the Play run mode. Main thread only
        static EditorDocuments& GetEditorDocuments() {
            return *GetInstance()._editorDocuments;
        }

        /// The sources of the documents that the `doc_*` control methods edit (`.claude/rules/control-document-api.md`). Main thread only
        static ContentDocuments& GetContentDocuments() {
            return *GetInstance()._contentDocuments;
        }

        static SceneEditHistory& GetSceneEditHistory() {
            return *GetInstance()._sceneEditHistory;
        }

        /// Whether the game runs or its scenes are edited (`Edit/CLAUDE.md`, "Play session"). Main thread only
        static PlaySession& GetPlaySession() {
            return *GetInstance()._playSession;
        }

        /// What the draws of the edited scenes wrote, which a save leaves out (`Edit/CLAUDE.md`, "What a draw writes"). Main thread only
        static DrawWriteLedger& GetDrawWriteLedger() {
            return *GetInstance()._drawWriteLedger;
        }

        /// What the node files held when the instances of the loaded scenes were made from them, over the file system of this class. Main thread only
        static NodeFileImages& GetNodeFileImages() {
            return *GetInstance()._nodeFileImages;
        }

        /// Takes changed node files into the loaded scenes, edited or running (`Edit/CLAUDE.md`, "A changed node file"). Main thread only
        static NodeFileSync& GetNodeFileSync() {
            return *GetInstance()._nodeFileSync;
        }

        /// Takes changed `.glb` files in while the editor runs (`Model/CLAUDE.md`, "Reload of a changed file"). Main thread only
        static ModelHotReload& GetModelHotReload() {
            return *GetInstance()._modelHotReload;
        }

        /// Takes changed images of `assets` into the cached textures (`Resource/CLAUDE.md`, "Reload of a changed image"). Main thread only
        static TextureHotReload& GetTextureHotReload() {
            return *GetInstance()._textureHotReload;
        }

        /// Takes changed screen files of `assets` into the canvases that show them (`UI/CLAUDE.md`, "A changed screen file"). Main thread only
        static UIDocumentHotReload& GetUIDocumentHotReload() {
            return *GetInstance()._uiDocumentHotReload;
        }

        /// The sound: clips on the voices of the backend the application fabric sets (`Audio/CLAUDE.md`); no backend in the gtest executable
        static AudioManager& GetAudio() {
            return *GetInstance()._audioManager;
        }

        /// The values scripts keep between launches (`Save/CLAUDE.md`, "The script store"); in memory only until the application says where. Main thread only
        static ScriptStore& GetScriptStore() {
            return *GetInstance()._scriptStore;
        }

        static UIInput& GetUIInput() {
            return *GetInstance()._uiInput;
        }

        /// The held actions and axes of the keys, the mouse and the gamepads (`Input/InputMap.h`). Main thread only
        static InputMap& GetInputMap() {
            return *GetInstance()._inputMap;
        }

        /// Whether the cursor is captured for mouse look (`Input/CursorCapture.h`). Main thread only
        static CursorCapture& GetCursorCapture() {
            return *GetInstance()._cursorCapture;
        }

        /// The action names of the components (`Input/ActionsLibrary.h`). Main thread only
        static ActionsLibrary& GetActionsLibrary() {
            return *GetInstance()._actionsLibrary;
        }

        /// Where the tools find the tutorial a game runs: it attaches its `TutorialRunner` here (`Tutorial/CLAUDE.md`). Main thread only
        static TutorialHub& GetTutorials() {
            return *GetInstance()._tutorials;
        }

        static UIEnvironment& GetUIEnvironment() {
            return *GetInstance()._uiEnvironment;
        }

        /// The variables that UI text is bound to (`text="Score: {score}"`)
        static UIVars& GetUIVars() {
            return *GetInstance()._uiVars;
        }

        /// The series of points that charts draw (`UIChartData`)
        static UIChartData& GetUIChartData() {
            return *GetInstance()._uiChartData;
        }

        /// The window stack and the pop-up queue of the app (`UIWindowLayer` shows them)
        static UIWindows& GetUIWindows() {
            return *GetInstance()._uiWindows;
        }

        /// The string table of the UI (`text="{#menu.start}"`), loaded from `config/UIStrings.xml` when the game ships one
        static UIStrings& GetUIStrings() {
            return *GetInstance()._uiStrings;
        }

        /// The colour themes of the UI (`color="@primary"`), loaded from `config/UIThemes.xml` when the game ships one; `SetTheme` switches the open screen at its next draw
        static UIThemes& GetUIThemes() {
            return *GetInstance()._uiThemes;
        }

        // Pre-initialization function (FileSystem, AssertHandlers, runtime ITests)
        void OnApplicationPreInit(PassKey<Application>);

        // The services of `--cook=<dir>` (Cook/CLAUDE.md): the file system with its mounts and the task manager that ConfigManager loads on, nothing
        // of the window, the logger, the widgets or the rest of InitializeCoreServices. OnCookDeinit stops the task manager
        void OnCookInit(PassKey<Application>);
        void OnCookDeinit(PassKey<Application>);

        // Core services for the gtest executable: the same services as OnApplicationPreInit,
        // without running the runtime ITests and with the debugger break on assert disabled
        void OnTestEnvironmentInit(PassKey<Tests::EngineEnvironment>);
        void OnTestEnvironmentDeinit(PassKey<Tests::EngineEnvironment>);

        // A test builds its scenes from an XML string and owns the manager. Components that switch scenes ask CoreManager::GetSceneManager(), which is
        // empty in the gtest executable, so the test hands its manager over here (and an empty pointer back at the end)
        void SetSceneManagerForTest(IntrusivePtr<SceneManager> manager, PassKey<Tests::EngineEnvironment>);

        // A test reads a config of its own (a clip by name) through CoreManager::GetConfigManager(): it hands its manager over here and gets the one
        // it replaced, which it hands back at the end. Nothing keeps a pointer to the manager in the test executable (no file watcher)
        UniquePtr<ConfigManager> SwapConfigManagerForTest(UniquePtr<ConfigManager> manager, PassKey<Tests::EngineEnvironment>);
        UniquePtr<ScriptStore> SwapScriptStoreForTest(UniquePtr<ScriptStore> store, PassKey<Tests::EngineEnvironment>);
        // A test puts an index and a backend of its own in place of a page's
        UniquePtr<RemoteContent> SwapRemoteContentForTest(UniquePtr<RemoteContent> content, PassKey<Tests::EngineEnvironment>);

        // The part of OnGameCycle that a pause skips (game time of the tasks, tasks, tweens, scene update), so a test can run it without a window and the widgets
        void UpdateGameForTest(FrameKind kind, PassKey<Tests::EngineEnvironment>);

        // Application initialization function; @p requested is the run mode Application::Initialize settled on (the widgets resolve it for this build)
        void OnApplicationInit(PassKey<Application>, RunMode requested);

        // Starts the platform backend of the FileWatcher when @p enabled (ShouldWatchFiles decides), else leaves it idle. Before OnApplicationInit, so what it creates can watch
        void StartFileWatching(PassKey<Application>, bool enabled);

        // The game cycle of one frame; @p kind is what PlayPause decided. A Held frame still polls input, answers the control API, updates the widgets and draws,
        // but advances neither game time, tasks, tweens nor the scene
        void OnGameCycle(PassKey<Application>, FrameKind kind);

        // The main loop between its frames (`Time/CLAUDE.md`, "The loop"): for Application::RunFrame, and for a test that plays the loop

        /// In place of a frame on the manual clock between steps and in the background: the window stays alive and control requests are answered
        /// (Control/CLAUDE.md). What it waits is no part of the next frame's time
        void RunIdleCycle();

        /// What the loop does at @p now: a frame, or a wait. With FramePacingMode::Always it is a frame, and no service is asked
        [[nodiscard]] FramePlan PlanFrame(std::chrono::steady_clock::time_point now);

        /// An iteration that runs no frame, for a plan that is none: waits (never in a page), moves the clocks over a sleep, takes the changed files and
        /// feeds the music. @p clock is asked after the wait
        void RunSleepCycle(const FramePlan& plan, FunctionRef<std::chrono::steady_clock::time_point()> clock);

        /// Around a frame that runs: FrameDemand::BeginFrame and EndFrame. A language, a theme, a UI variable or an active scene that moved in between
        /// asks for one more frame, since what was drawn before the change does not show it
        void BeginDemandedFrame(std::chrono::steady_clock::time_point now);
        void EndDemandedFrame();

        // Called by Application when the application shuts down
        void OnApplicationDeinit(PassKey<Application>);

    private:
        // FileSystem, TaskManager, ConfigManager, Logger, AssertHandlers, ShaderLibrary, ResourceManager, TextureLibrary, FontAtlasLibrary, UIEnvironment, UIStrings, UIThemes, the audio settings, the
        // render quality, the builtin control methods
        void InitializeCoreServices();

        // `FileWatcher::Update` and what takes its changes outside the callbacks, asking for a frame when either did something
        void UpdateFileConsumers();

        // Game time of the delayed tasks, tasks, tweens and the scene update: everything a Held frame leaves out. Does nothing for FrameKind::Held
        void UpdateGame(FrameKind kind);

        [[nodiscard]] FrameSources GatherFrameSources() const;

        /// What a frame shows that can move without anybody asking for another one
        struct ShownState {
            uint64_t strings = 0;
            uint64_t themes = 0;
            uint64_t vars = 0;
            uint64_t charts = 0;
            uint64_t windows = 0;
            const Scene* scene = nullptr;

            bool operator==(const ShownState&) const = default;
        };

        [[nodiscard]] ShownState GetShownState() const;

        ShownState _shownAtFrameStart;

        // Declaration order is construction order and the reverse of destruction order, as for members held by value: the constructor creates the
        // services in this order and the order comments below still hold
        UniquePtr<FrameDemand> _frameDemand;  // first, so destroyed last: what holds a token of it (a tween, a widget, a component) goes before
        UniquePtr<CommandLine> _commandLine;
        UniquePtr<FileSystem> _fileSystem;
        UniquePtr<RemoteContent> _remoteContent;        // before the scenes and their components, which hold its files
        UniquePtr<FileWatcher> _fileWatcher;            // after _fileSystem, which it resolves paths with; the handles of the services below must not outlive it
        UniquePtr<EditorDocuments> _editorDocuments;    // before every widget: their handles must not outlive it
        UniquePtr<ContentDocuments> _contentDocuments;  // before every widget: their handles must not outlive it
        UniquePtr<SceneEditHistory> _sceneEditHistory;  // before every widget, which may record into it; it holds no object of a scene
        UniquePtr<PlaySession> _playSession;            // holds the scenes as data only
        UniquePtr<NodeFileImages> _nodeFileImages;      // over _fileSystem
        UniquePtr<NodeFileSync> _nodeFileSync;          // over _nodeFileImages; its watch goes before _fileWatcher
        UniquePtr<ConfigManager> _configManager;
        IntrusivePtr<LoggerManager> _loggerManager;
        IntrusivePtr<AssertHandlerManager> _assertHandlerManager;
        UniquePtr<TestManager> _testManager;
        UniquePtr<ResourceManager> _resourceManager;
        UniquePtr<ModelHotReload> _modelHotReload;            // over _resourceManager; its watch goes before _fileWatcher
        UniquePtr<TextureHotReload> _textureHotReload;        // over _resourceManager; its watch goes before _fileWatcher
        UniquePtr<UIDocumentHotReload> _uiDocumentHotReload;  // over _resourceManager; its watch goes before _fileWatcher
        UniquePtr<WidgetManager> _widgetManager;
        UniquePtr<EventsProviderManager> _eventsProviderManager;
        UniquePtr<Clipboard> _clipboard;
        UniquePtr<AudioManager> _audioManager;
        UniquePtr<MainWindowManager> _mainWindowManager;
        UniquePtr<RendererManager> _rendererManager;
        UniquePtr<RenderQuality> _renderQuality;
        // Declared before _sceneManager, so they outlive the scenes: a canvas unregisters from UIInput when its scene is destroyed
        UniquePtr<UIInput> _uiInput;
        UniquePtr<UIEnvironment> _uiEnvironment;
        UniquePtr<UIVars> _uiVars;
        UniquePtr<UIChartData> _uiChartData;
        UniquePtr<UIWindows> _uiWindows;
        UniquePtr<UIStrings> _uiStrings;
        UniquePtr<UIThemes> _uiThemes;
        UniquePtr<TutorialHub> _tutorials;
        UniquePtr<ActionsLibrary> _actionsLibrary;  // before _sceneManager: the components of the scenes add to it
        UniquePtr<InputMap> _inputMap;              // after _actionsLibrary, which its names go into, and before _sceneManager, whose components read it
        UniquePtr<CursorCapture> _cursorCapture;
        IntrusivePtr<SceneManager> _sceneManager;
        UniquePtr<DrawWriteLedger> _drawWriteLedger;  // after _sceneManager: the elements it holds go as those of the scenes do
        UniquePtr<ShaderCache> _shaderCache;          // before _shaderLibrary: the library keeps a pointer to it
        UniquePtr<ShaderLibrary> _shaderLibrary;
        UniquePtr<ShaderReloader> _shaderReloader;  // after _shaderLibrary and _fileWatcher: it holds the one and watches through the other
        UniquePtr<TextureLibrary> _textureLibrary;
        UniquePtr<FontAtlasLibrary> _fontAtlasLibrary;
        UniquePtr<UIBoxTextureCache> _uiBoxTextureCache;
        UniquePtr<Time> _time;
        UniquePtr<PlayPause> _pause;
        UniquePtr<Telemetry> _telemetry;  // before _lifecycle, which stores it
        UniquePtr<AppLifecycle> _lifecycle;
        UniquePtr<Device> _device;
        // A setter may point into a scene: OnApplicationDeinit and OnTestEnvironmentDeinit Clear() it first. Declared after _sceneManager on purpose: the
        // destructor then drops the tweens before the scenes go, a second guarantee besides Clear(); moving it above _sceneManager could break that silently
        UniquePtr<TweenManager> _tweenManager;
        UniquePtr<FrameStatsCollector> _frameStats;
        UniquePtr<PoolStringMonitor> _poolStringMonitor;  // before _controlService, whose methods read it
        UniquePtr<ControlService> _controlService;
        UniquePtr<ScriptStore> _scriptStore;
        UniquePtr<EngineScenarioHost> _scenarioHost;
        UniquePtr<ScenarioControl> _scenarios;                    // over _scenarioHost and _controlService
        UniquePtr<SceneDocumentSource> _sceneDocuments;           // after the services it refers to; made with the control methods
        UniquePtr<ContentDocumentsHandle> _sceneDocumentsHandle;  // after its source, and so after ContentDocuments
        UniquePtr<NodeFileDocumentSource> _nodeFileDocuments;     // after the services it refers to; made with the control methods
        UniquePtr<ContentDocumentsHandle> _nodeFileDocumentsHandle;
        UniquePtr<EditorDocumentsHandle> _nodeFileRowsHandle;  // both handles after their source
        UniquePtr<UIFileDocumentSource> _uiFileDocuments;      // after the services it refers to; made with the control methods
        UniquePtr<ContentDocumentsHandle> _uiFileDocumentsHandle;
        UniquePtr<EditorDocumentsHandle> _uiFileRowsHandle;    // both handles after their source
        UniquePtr<XmlShapeDocumentSource> _xmlShapeDocuments;  // after the services it refers to; made with the control methods
        UniquePtr<ContentDocumentsHandle> _xmlShapeDocumentsHandle;
        UniquePtr<EditorDocumentsHandle> _xmlShapeRowsHandle;  // both handles after their source
        UniquePtr<MaterialDocumentSource> _materialDocuments;  // after the services it refers to; made with the control methods
        UniquePtr<ContentDocumentsHandle> _materialDocumentsHandle;
        UniquePtr<EditorDocumentsHandle> _materialRowsHandle;  // both handles after their source
    };

}  // namespace BECore
