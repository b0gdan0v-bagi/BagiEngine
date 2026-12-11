# BECore Module Guidelines

## CoreManager

Service locator (`GameManager/CoreManager.h`): a static getter per subsystem (`GetFileSystem()`, `GetConfigManager()`, `GetLoggerManager()`, `GetResourceManager()`, `GetTaskManager()`, `GetSceneManager()`, `GetWidgetManager()`, `GetRenderer()`, `GetTextureLibrary()`, `GetShaderLibrary()`, `GetTime()`, `GetTweens()`, `GetFrameStats()`, `GetFileWatcher()`, ...). A new global service goes here, not into another `Singleton`. Every service is held by pointer and only forward-declared: a file that uses what a getter returns includes that service's header itself (`Time/Time.h` for `GetTime()`); member order is construction order. `GetCommandLine()` is the program's arguments (`Application/CommandLine.h`), filled by `Application::SetArguments`: a game reads its flags there, never from `Application`, so a test can set them; a reflected struct reads them through `CommandLineDeserializer`.

**Lifecycle** (called from `Application`, each takes `PassKey<Application>`):

| Call | Does |
|------|------|
| `OnApplicationPreInit` | `InitializeCoreServices()`, then runs the enabled runtime `ITest`s through `TestManager` |
| `StartFileWatching` | between the two: starts the platform backend of `GetFileWatcher()` when `Application` says so (the `fileWatch` attribute, see Run mode); `OnApplicationDeinit` and the test deinit `Stop()` it |
| `OnApplicationInit(requested)` | creates the widgets of the requested run mode (see below), builds `SceneManager` from `SceneConfig` |
| `OnGameCycle` | events → `Clipboard::Update` → `UITextInput::Update` → `FileWatcher::Update` → control commands (`ControlService::Drain`) → `PlaySession::ApplyRequests` → `NodeFileSync::Update` → `TaskManager::Update` → `TweenManager::Advance` → scene update → `AudioManager::Update` → widgets update → queued events → `DrawScreenAll` → `DrawAll` |
| `OnIdleCycle` | the manual clock between steps instead of `OnGameCycle`: events → `FileWatcher::Update` → `Drain` → `NodeFileSync::Update` → `AudioManager::Update(0)` → wait for a request (up to 8 ms; not on the web). No frame runs |
| `PlanFrame`, `RunSleepCycle` | only with frames on demand: an iteration that nothing asked a frame of (`Time/CLAUDE.md`, "The loop") |
| `OnApplicationDeinit` | `TweenManager::Clear` (no callbacks), `ControlService::Shutdown`, `FileWatcher::Stop`, `TaskManager::Shutdown` |

`Application::Cleanup` runs before `OnApplicationDeinit`, in this order: stop the control server (when `--control` started one), `GameManager::Shutdown`, `FontAtlasLibrary::Clear()`, `UIBoxTextureCache::Clear()`, `WidgetManager::DestroyAll()`, then `ApplicationCleanUpEvent` (its handlers: the renderer and the window, and the other cleanup handlers such as `RmlUiRuntime::Shutdown` and `RenderProbeComponent`), then `OnApplicationDeinit`. The font atlas, the box textures and the widgets own GPU objects (glyph pages, the viewport's target, ImGui's descriptors), so they are direct calls and not handlers of `ApplicationCleanUpEvent`: the event channel calls the handlers in the reverse order of the subscription (`Events/CLAUDE.md`), so the renderer's `Destroy` would run first and free the device under them. `DestroyAll` waits for the GPU, then destroys the widgets last-created-first (`.claude/rules/widgets-module.md`, "Widget Lifecycle").

**`InitializeCoreServices()` order:** CRT debug hooks → temporary `OutputSink` + `StackTraceHandler` → `FileSystem` → `TaskManager` → `ConfigManager` → `LoggerManager` → `AssertHandlerManager` → `ShaderLibrary` (index only) → `ResourceManager` → `TextureLibrary` → `FontAtlasLibrary` → `UIEnvironment` → `UIStrings` (a game's `config/UIStrings.xml`) → `UIThemes` → `AudioManager` (`config/AudioConfig.xml`; the backend comes later) → the control methods (`RegisterControlBuiltins`, then `Register<UI|Scene|SceneNode|SceneSnapshot|ScenePut|SceneGroup|ScenePick|SceneClick|SceneSave|ContentValidate|Input|ImGuiInput|Profiler|PoolStrings|Clipboard|Audio|Tutorial|FileWatch|EditorState|Document|Play>Control`).

## Run mode

`mode` in `config/ApplicationConfig.xml` (`RunMode`, `Application/RunMode.h`) picks the widget set that `WidgetManager::CreateRequestedWidgets` creates. The mode is a field of the reflected `ApplicationConfig` (`Application/ApplicationConfig.h`, `ApplicationConfig::_mode`, read by `LoadApplicationConfig()`): the mode the config asks for; `--editor` or `--game` on the command line overrides it for one run (`RequestedRunMode`, the file untouched; both together stop the start-up with a log line), and the result is the **requested** mode, the one `Application::Initialize` hands to `OnApplicationInit`; an unknown value keeps `Editor` and is one `LOG_ERROR` (`Config 'ApplicationConfig': mode: Invalid enum value: 'x'`) that `Application::Initialize` writes once. `ResolveRunMode` returns the mode that **runs** in this build.

| Mode | Widgets from | What runs |
|------|--------------|-----------|
| `Editor` (engine default) | `config/WidgetsConfig.xml` | ImGui, the editor panels, the scene in `ViewportWidget` (offscreen target) |
| `Game` | `config/GameWidgetsConfig.xml` | `SceneRenderWidget`: no ImGui, the scene is drawn straight into the back buffer |

**The build decides.** The editor panels are compiled only with `BE_WITH_EDITOR` (`kEditorBuilt` in `RunMode.h`; the option: `cmake/CLAUDE.md`, "The editor option"; desktop Debug builds always have it, a single-config Release does not; a web build only with `ON` (preset `web-editor`), whose page adds `--editor` over the web overlay's `mode="Game"`: `src/main.cpp`). A build without the editor has only `Game`: `Editor` requested there is `Game`, with one `LOG_WARNING` that names `BE_WITH_EDITOR=OFF`; no error, so the engine's own default `mode="Editor"` starts a Release build. `CreateRequestedWidgets` resolves the mode and logs `Run mode: <resolved mode>`.

`--headless` (`Control/CLAUDE.md`) runs either mode: the Editor runs on the SDL software renderer and the dummy driver (`--headless --editor`; `status.runMode` tells the mode that runs). In Game mode `SDLEventsProvider` forwards every mouse event (no ImGui context captures it), in Editor mode `ViewportWidget` re-emits them viewport-local; both go through `CoreManager::GetUIInput()` first (`SDL/CLAUDE.md`, "Input and window metrics"). Either way the position is in render output pixels, not scene units: a scene with a view size is scaled to the output, so a handler maps the position with `Scene::ScreenToSceneX/Y` (`Scene/CLAUDE.md`, "View size"). Code that touches ImGui outside a widget must check `ImGui::GetCurrentContext()` first.

A game starts in Game mode by shipping its own `config/ApplicationConfig.xml` with `mode="Game"`. A game's file replaces the engine's whole file, so it repeats `type`, `renderer` and `path`, and the child `<clearColor r g b a/>` that the frame starts with. To open a game in the editor, start it with `--editor` or set `mode="Editor"` there (in a build with the editor). The attribute `fileWatch` (`Auto`, `On`, `Off`; default `Auto`) says whether the `FileWatcher` runs (`FileSystem/CLAUDE.md`, "FileWatcher"). The attribute `taskFrameBudgetMs` (milliseconds per frame for the background tasks of a single-thread build, `TaskSystem/CLAUDE.md`) is optional. A game can also ship its own `GameWidgetsConfig.xml` (for example to add `ImGuiWidget` for a HUD).

**Edit at start** (a build with the editor): `Application::Initialize` calls `PlaySession::BeginEditing()` (`Edit/CLAUDE.md`, "Play session"), so the game is not started until a Play. The Game mode, `--replay` and `--record` play at once.

**Switching at run time** (only in a build with the editor; `WidgetManager::RequestMode` / `RequestToggle` / `ApplyPendingMode` exist only under `#if BE_WITH_EDITOR`, `GetMode()` always):

- **Ctrl+Shift+E** (`IsEditorToggle`: key `SDLK_E`, left or right Ctrl and Shift, no Alt or Cmd, no key repeat; constants in `RunMode.h`) switches Game and Editor. `Application` reads it from the raw `SDLEvents::SDLEventWrapper`, which is emitted before the ImGui capture check, so the chord also works while an ImGui text field has the keyboard. It only stores a request (`RequestToggle`; a later request wins, asking for the running mode clears the request, two toggles in a row cancel out).
- The switch is applied at the end of the frame, after the present and before `LogEvent::Flush()` (`Application::RunFrame`), never inside `UpdateAll` / `DrawScreenAll` / `DrawAll`: ImGui's frame is open there and a widget cannot be destroyed in the middle of its own call. The manual-clock idle branch has no frame, so it applies nothing.
- The order of `ApplyPendingMode`: (1) `IRenderer::WaitIdle()` (the GPU may still read what the widgets own; skipped without a renderer), (2) destroy every widget, last created first (their subscriptions go with them), (3) create the widgets of the new mode with `CreateWidgets(mode)`, (4) log `Run mode: <name>`.
- Two widgets own global state and give it back when destroyed: `ImGuiWidget` shuts ImGui down (waits for the GPU first), `ViewportWidget` clears the safe-area override of `UIEnvironment` and releases its render target.
- **Lost at a switch:** unsaved edits of the editor panels (staged config changes), a mouse button pressed in the viewport and not yet released, the forced view variant of the viewport (its size, safe area and overlays are an editor setting and come back), the selection of the scene editor.
- A switch to the Game mode plays the edited scenes; back in the editor the Play goes on, and its Stop restores them. Leaving the editor releases its pause and sets the time scale to normal.
- With `--headless` the chord is ignored with a warning (a headless window gets no keys).
- No test covers the real ImGui and Vulkan teardown: check it by hand (switch ten times, quit in Editor mode).

## Frame order and time

`Application::RunFrame` does this once per frame (`Run` repeats it until the application stops; with frames on demand an iteration may run none):

| # | Stage | Where | Does |
|---|-------|-------|------|
| 0 | Clock | `GamePause::BeginFrame` decides the kind; then `Time::Tick` (Running), `Time::Advance(step seconds)` (Stepped, the manual clock) or `Time::Hold` (Held) | Measures or sets the frame time; every value below is fixed for the rest of the frame |
| 0b | Frame | `IRenderer::BeginFrame(clearColor)`, after `NewFrameEvent` | Names the frame's colour before any widget: SDL fills the back buffer, Vulkan opens its pass at the first draw (`Vulkan/CLAUDE.md`) |
| 1 | Input | `EventsProviderManager::ProcessEvents`, then `Clipboard`, `UITextInput` and `FileWatcher` `Update` | Window, mouse and keyboard events become `SDLEvents`, the mouse through `UIInput` first (`Input/CLAUDE.md`); `InputEvents::ActionEvent` comes from components such as `ClickableComponent`, a pointer target of `UIInput`; the clipboard answers its reads and emits `PasteEvent` (`Clipboard/CLAUDE.md`); the file watcher delivers the paths that were quiet for its settle window (`FileSystem/CLAUDE.md`) |
| 1b | Commands | `ControlService::Drain` | Requests of the external control API run here, so they see this frame's input (`Control/CLAUDE.md`) |
| 2 | Tasks | `TaskManager::Update` | Delayed tasks that are due and the tasks queued for the main thread (not in a Held frame, nor the tweens and the logic below) |
| 2b | Tweens | `TweenManager::Advance(dt)` | Every running tween moves by the frame time and its setters write the values, so the logic below reads them (`Animation/CLAUDE.md`) |
| 3 | Logic | `SceneManager::UpdateAll` | Fixed steps (zero or more, constant), each `SceneFixedUpdateEvent` then `SceneSimulationEvent`; then `SceneUpdateEvent` (once, with the frame time) |
| 3b | Music | `AudioManager::Update(dt)` | Every kind of frame, a Held one too: the fades move by the frame time, the music is decoded ahead (`Audio/CLAUDE.md`, "Music") |
| 4 | Render | `WidgetManager::UpdateAll`, `DrawScreenAll`, `DrawAll` | Editor: UI and `Scene::Draw()` through `ViewportWidget`, then ImGui render. Game: `Scene::Draw()` through `SceneRenderWidget::DrawScreen`. `Scene::Draw()` draws in layer order: the system loops over the scene's draw list: the quad and the sprite it draws itself, and it calls `IComponent::OnDraw()` of the other components (`Scene/CLAUDE.md`). Present at the end of the frame |

**While the scenes are edited** (`PlaySession::IsEditing()`, `Edit/CLAUDE.md`, "Play session") stages 2 to 3 are `TaskManager::Update` alone, in a Held frame too, for the editor's loads: no game time passes, no tween moves and no scene updates.

Logic reads input and writes state; render only reads state. Do not draw from `SceneUpdateEvent` handlers and do not change game state from `OnDraw()`.

After the present and `LogEvent::Flush()` the loop calls `ControlService::EndFrame()`: it runs the frame end hooks and counts down a control call that waits for frames (a `step`, a `screenshot`). Then `FrameArena::Advance()` gives the frame's memory back (`Memory/CLAUDE.md`, "Frame arena") and the profiler's frame mark (`BE_PROFILE_FRAME`) follows; the stages above are profiler zones (`Profiler/CLAUDE.md`).

With the manual clock (`--manual-clock`, `Control/CLAUDE.md`) `Application::RunFrame` skips the whole frame unless a `step` or another deferred control call asks for one, and calls `CoreManager::OnIdleCycle` instead. The frame it does run is a Stepped frame of the pause, the same as above, so game logic cannot tell the clocks apart except that `deltaTime` is what the client asked for.

**Time** (`CoreManager::GetTime()`, `Time/Time.h`): `GetDeltaTime()` is the seconds the last frame took, `GetTotalTime()` the game time since the first frame (more than the sum of the frame times after a skipped wait of the loop: `Time/CLAUDE.md`), `GetFrameCount()` counts frames from 1. The frame time is clamped to `Time::kMaxFrameTime` (0.25 s), so a pause in the debugger is one long frame, not a jump. Scale movement and animation by `SceneUpdateEvent::deltaTime`, never by "per frame" constants. Logic that must give the same result at any frame rate (physics-like integration, replays) goes into `SceneFixedUpdateEvent`: its `deltaTime` is always `Time::GetFixedDeltaTime()` (1/60 s by default), and the leftover time carries over to the next frame, so the number of steps per second is constant.

**Pause** (`CoreManager::GetPause()`, `Time/GamePause.h`): the one object that stops the game; the editor, the control API and the manual clock all drive it, none keeps a pause of its own. `BeginFrame()` decides every frame once, before anything else: `Running` (not paused), `Stepped` (paused and a step is pending: it uses one step up and advances the game by that step's seconds) or `Held` (paused, nothing pending). Resuming drops pending steps, pausing keeps them. A held frame is not a game frame: `Time::Hold()` leaves total time and frame count as they are, reads delta and fixed steps as 0 and moves the wall-clock mark of `Tick()` to now, so the first frame after the pause measures one frame and not the time spent paused. Window, input polling and drawing still run in a held frame (ImGui and the control API need them); game time, tasks, tweens and the scene update do not.

The GoogleTest executable (`tests/`) brings up the same services through `OnTestEnvironmentInit(PassKey<Tests::EngineEnvironment>)`. That path skips `TestManager` and disables `DebugBreakHandler`, so a failed assert is reported by gtest instead of trapping the process. See `.claude/rules/tests-module.md`.

## Subsystem guides

Nested `CLAUDE.md` files in `BECore/`: `Animation/` (easing, `Lerp`, `TweenManager`, `Timeline`, `co_await` of a tween), `Audio/` (the sound: clips, voices, buses, the backend), `Bindings/` (event to method bindings in data), `Board/` (items on a board), `Clipboard/` (the text clipboard service, its backends and `PasteEvent`), `Clips/` (animation clips as data, played on a node by reflection paths), `Lifecycle/` and `Device/` (`mobile/CLAUDE.md`), `Config/` (ConfigManager, `XmlNode`, `MakeFromConfig`), `Control/` (external control API core, JSON rules), `File/` (files over SDL3: open, whole-file read, atomic write), `FileSystem/` (virtual paths and mount points), `Save/` (save games: slots, the game id and version envelope), `Scene/` (scene graph and components), `Particles/` (a 2D particle effect: data, simulation, `ParticleEmitterComponent`), `Logger/`, `Model/` (3D models from `.glb`), `PoolString/` (interned identifiers), `Profiler/` (zones, frame marks, counters, the Chrome trace, allocation counts; `HowToProfile.md`), `Resource/`, `Random/` (`Rng`, the deterministic counter-based generator for replays and saves), `Reflection/` (the type registry), `Rules/` (selector rules with specificity baked into dense tables), `Skeleton2D/` (2D skeletal animation), `Values/` (`Value<T>`: a literal or a read of a field of a context object, loaded from content), `Text/` (fonts, layout, glyph atlases, `TextComponent`), `Threading/` (the engine's lock and thread types, the allowed raw uses), `Time/` (the clock, the pause, frame demand, wakes), `Tutorial/` (guided steps described in data), `UI/` (in-game UI: canvases, adaptive layout, validator).

## Assert (CRTDebugHook, StackTrace)

- **CRTDebugHook** (`InstallCRTDebugHooks()`): captures CRT debug reports (heap corruption, invalid params) with a stack trace. Windows Debug builds only; installed first in `InitializeCoreServices()`. Every other build is a no-op; only a Windows Release build prints one stderr line ("Skipped"). Other platforms print nothing, because the browser console shows stderr as an error and the web smoke rejects it.
- **StackTrace** (`CaptureAndPrintStackTrace()`): cross-platform stack capture for assertion failures; uses DbgHelp/PDB on Windows, where one lock covers the init and every `Sym*` call (DbgHelp is single-threaded).
- **PlatformDebug.h** (`ENGINE_DEBUG_BREAK()`): the debug break per platform; on the web (`PLATFORM_WEB`) it is `__builtin_trap()` (the page stops with a wasm trap), the same as on Linux.
- **LogHandler** writes the assert line with the file and line of the assert and flushes it on the main thread, so a trap right after loses nothing.
- **Threads**: any thread may fail an assert. `AssertEvent` takes one recursive lock of its own around `Emit`, `Subscribe`, `Unsubscribe` and `UnsubscribeAll` (the channel is "one thread only"), so handlers run on the failing thread one at a time and need no lock for state only they touch; the lock is raw because an engine `Mutex` asserts in its own lock-order check. A connection dropped by a `SubscriptionHolder` takes no lock, which holds for handlers that live to shutdown (the task pool is joined first); remove one earlier with `AssertEvent::UnsubscribeAll(handler)` first (`IAssertHandler::Disconnect()` does both). `AssertHandlerManager::Initialize` sorts the handlers by `priority` (stable), disconnects them all and connects them again from the highest number to the lowest, so the lowest runs first whatever the order of the config.
- Macros, handlers and `AssertEvent`: `.claude/rules/tests-module.md`.

## Logging before the sinks exist

`LogEvent::Emit` only pushes into a lock-free global ring buffer; sinks get entries when `LogEvent::Flush()` runs on the main thread (once per frame, and after `Fatal` on the main thread). Logs written during early init therefore reach the sinks once `LoggerManager` has created them. Details in `Logger/CLAUDE.md`.

## File Organization

- One class per file: `ClassName.h` + `ClassName.cpp`.
- GoogleTest tests live in `tests/<Module>/` (a game's in the `tests/` of its repository); only runtime `ITest`s live in `BECore/Tests/`.
- Reflected engine classes (`BE_CLASS`, `BE_EVENT`) need their directory in `source_dirs` / `scan_dirs` of `CI/meta_generator/reflection_targets.json`, then re-run `cmake --preset ...`. A game's reflected classes are covered by its own `be_add_game_reflection`.
