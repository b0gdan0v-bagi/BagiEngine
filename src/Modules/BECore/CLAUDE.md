# BECore Module Guidelines

## CoreManager

Service locator (`GameManager/CoreManager.h`): a static getter per subsystem. A new global service goes here, not into another `Singleton`. Services are only forward-declared: a file that uses what a getter returns includes that service's header itself (`Time/Time.h` for `GetTime()`). Member order is construction order. An app reads its command line flags from `GetCommandLine()`, never from `Application`, so a test can set them. The arguments and the program path there are UTF-8; on Windows `src/main.cpp` makes them so from the wide command line.

**Lifecycle** (called from `Application`, each takes `PassKey<Application>`):

- `OnApplicationPreInit` runs `InitializeCoreServices()`, then the enabled runtime `ITest`s.
- `StartFileWatching` comes between the two inits and starts the `FileWatcher` backend when `Application` asks for it (`fileWatch`, see "Run mode").
- `OnApplicationInit(requested)` creates the widgets of the run mode, then `SceneManager` from `SceneConfig`.
- `OnGameCycle` is one frame ("Frame order and time"). `RunIdleCycle` replaces it on the manual clock between steps and in the background: control requests are served, no frame runs, and the wait is no part of the next frame's time.
- `PlanFrame`, `RunSleepCycle`: only with frames on demand (`Time/CLAUDE.md`, "The loop").
- `OnApplicationDeinit`: tweens are cleared without callbacks, the control service shuts down, the shader reloader (it waits for a running compile) and the file watcher stop before the task system goes.

`Application::Cleanup` runs before `OnApplicationDeinit`: it stops the MCP and control servers and the app, clears the font atlas and the box textures, calls `WidgetManager::DestroyAll()`, and only then emits `ApplicationCleanUpEvent`, whose handlers free the renderer and the window. Whatever owns GPU objects is cleared by a direct call and not by a handler of that event: handlers run in reverse order of subscription (`Events/CLAUDE.md`), so the renderer would free the device under them.

`InitializeCoreServices()` builds `FileSystem`, `TaskManager` and `ConfigManager` first, under a temporary log sink and stack trace handler, because the loggers and assert handlers are themselves built from config.

## Run mode

The `mode` attribute of `config/ApplicationConfig.xml` (`RunMode`, `Application/RunMode.h`) picks the widget set; `--editor` or `--play` overrides it for one run without touching the file (both together stop the start-up); an unknown value keeps `Editor` and is logged. That is the **requested** mode; `ResolveRunMode` gives the one that **runs** in this build.

| Mode | Widgets from | What runs |
|------|--------------|-----------|
| `Editor` (engine default) | `config/WidgetsConfig.xml` | ImGui, the editor panels, the scene in `ViewportWidget` (offscreen target) |
| `Play` | `config/PlayWidgetsConfig.xml` | `SceneRenderWidget`: no ImGui, the scene goes straight into the back buffer |

**The build decides.** The editor panels exist only with `BE_WITH_EDITOR` (`cmake/CLAUDE.md`, "The editor option"). Without it `Editor` resolves to `Play` with a warning and no error, so the engine's own default config starts a Release build.

Both modes run `--headless` (`Control/CLAUDE.md`). Mouse positions are render output pixels, not scene units, in either mode: a handler maps them with `Scene::ScreenToSceneX/Y` (`Scene/CLAUDE.md`, "View size"). Code that touches ImGui outside a widget checks `ImGui::GetCurrentContext()` first.

**A project's `ApplicationConfig`** (`--project`) does not set `control`, `controlPort`, `manualClock` or `headless`: a downloaded project must not open the control API, so they are read from the program's file below it (`LoadApplicationConfig`) and a warning names what was not taken. The command line sets them as ever.

An app starts in Play mode by shipping its own `config/ApplicationConfig.xml` with `mode="Play"`. That file replaces the engine's whole file, so it repeats `type`, `renderer`, `path` and the `<clearColor>` child. Its optional attributes `fileWatch` (`FileSystem/CLAUDE.md`, "FileWatcher") and `taskFrameBudgetMs` (`TaskSystem/CLAUDE.md`) sit beside them. An app may also ship its own `PlayWidgetsConfig.xml`.

**Edit at start** (a build with the editor): the app is not started until a Play (`Edit/CLAUDE.md`, "Play session"). The Play mode, `--replay` and `--record` play at once.

**Switching at run time** (only with the editor; `GetMode()` always exists):

- **Ctrl+Shift+E** is read from the raw `SDLEvents::SDLEventWrapper`, before the ImGui capture check, so it works while a text field has the keyboard. It only stores a request (`RequestToggle`): a later request wins, and two toggles cancel out. A package whose marker says `no-editor-switch` does not read it, nor the profiler's Ctrl+Shift+P. The leave guard may take the chord first (`mobile/CLAUDE.md`, "Lifecycle").
- The switch is applied at the end of the frame, after the present and before `LogEvent::Flush()`: inside the widget calls ImGui's frame is open and a widget cannot be destroyed in its own call. The idle branch of the manual clock has no frame and applies nothing.
- `ApplyPendingMode`: wait for the GPU, destroy every widget last-created-first, create the widgets of the new mode. A widget that set global state gives it back in its destructor (`.claude/rules/widgets-module.md`, "Widget Lifecycle").
- **Lost at a switch:** staged config changes of the panels, a mouse button held in the viewport, the viewport's forced view variant (its editor settings come back), the scene editor's selection.
- A switch to Play plays the edited scenes; back in the editor the Play goes on, and its Stop restores them. Leaving the editor releases its pause and sets the time scale to normal.
- With `--headless` the chord is ignored with a warning.
- No test covers the real ImGui and Vulkan teardown: check it by hand (switch repeatedly, quit in Editor mode).

## Frame order and time

`Application::RunFrame` does this once per frame (with frames on demand an iteration of the loop may run none):

| # | Stage | Where | Does |
|---|-------|-------|------|
| 0 | Clock | `PlayPause::BeginFrame`, then `Time::Tick`, `Advance` or `Hold` | Fixes the frame kind and time for the rest of the frame |
| 0b | Frame | `IRenderer::BeginFrame(clearColor)` | Names the frame's colour before any widget |
| 1 | Input | `EventsProviderManager::ProcessEvents`, `Clipboard`, `UITextInput`, `FileWatcher`, `ShaderReloader` | Events become `SDLEvents`, the mouse through `UIInput` first (`Input/CLAUDE.md`), where pointer targets emit `InputEvents::ActionEvent`; keys and unconsumed presses drive `InputMap`, which emits it too |
| 1b | Commands | `ControlService::Drain` | Control requests see this frame's input |
| 2 | Tasks | `InputMap::LatchMouseMovement`, `TaskManager::Update` | The mouse axes take what moved (a game frame only); due delayed tasks and tasks queued for the main thread |
| 2b | Tweens | `TweenManager::Advance(dt)` | Setters write before the logic reads them (`Animation/CLAUDE.md`) |
| 3 | Logic | `SceneManager::UpdateAll` | Zero or more fixed steps, each `SceneFixedUpdateEvent` then `SceneSimulationEvent`, then `SceneUpdateEvent` once |
| 3b | Music | `AudioManager::Update(dt)` | In every kind of frame, a Held one too |
| 4 | Render | `WidgetManager::UpdateAll`, `DrawScreenAll`, `DrawAll` | `Scene::Draw()` in layer order (`Scene/CLAUDE.md`), ImGui in the editor, then the present |

**While the scenes are edited** (`PlaySession::IsEditing()`) stages 2 to 3 are `TaskManager::Update` alone, in a Held frame too, for the editor's loads: the game clock of the delayed tasks stands, no tween moves, no scene updates. `Time` still ticks and `GetTotalTime()` grows, so what must stand in the editor asks `IsEditing()`.

Logic reads input and writes state; render only reads state. Do not draw from `SceneUpdateEvent` handlers and do not change app state from `OnDraw()`.

After the present and `LogEvent::Flush()` come `ControlService::EndFrame()` (frame end hooks, control calls waiting for frames), then `FrameArena::Advance()` (`Memory/CLAUDE.md`, "Frame arena") and the profiler's frame mark.

On the manual clock (`--manual-clock`) a frame runs only when a `step` or another deferred control call asks for one. It is a Stepped frame of the pause, so app logic cannot tell the clocks apart except that `deltaTime` is what the client asked for.

**Time** (`CoreManager::GetTime()`): `GetTotalTime()` is game time and can exceed the sum of the frame times after a skipped wait of the loop (`Time/CLAUDE.md`). A frame time is clamped to `Time::kMaxFrameTime`, so a debugger pause is one long frame and not a jump. Scale movement by `SceneUpdateEvent::deltaTime`, never "per frame". Logic that must give the same result at any frame rate (integration, replays) goes into `SceneFixedUpdateEvent`, whose `deltaTime` is always the fixed step; leftover time carries over.

**Pause** (`CoreManager::GetPause()`, `Time/PlayPause.h`) is the one object that stops the app: the editor, the control API and the manual clock all drive it, none keeps a pause of its own. A frame is `Running`, `Stepped` (paused, uses up one pending step) or `Held` (paused, nothing pending). Resuming drops pending steps, pausing keeps them. A held frame is not a game frame: total time and frame count stay, delta and fixed steps read 0, and the first frame after the pause does not measure the time spent paused. Window, input, control API and drawing still run.

The GoogleTest executable brings up the same services through `OnTestEnvironmentInit`, which skips the runtime `ITest`s and disables `DebugBreakHandler`, so a failed assert is reported by gtest instead of trapping the process.

## Assert (CRTDebugHook, StackTrace)

Any thread may fail an assert: a handler runs on that thread, under `AssertEvent`'s own lock.
Hooks, stack capture and the handler rules: `Assert/CLAUDE.md`; the macros: `.claude/rules/tests-module.md`.

## Logging before the sinks exist

`LogEvent::Emit` only pushes into a ring buffer and sinks get entries at `LogEvent::Flush()` on the main thread, so logs of early init still reach the sinks `LoggerManager` creates later (`Logger/CLAUDE.md`).

## File Organization

- One class per file: `ClassName.h` + `ClassName.cpp`.
- GoogleTest tests live in `tests/<Module>/` of their repository; only runtime `ITest`s live in `BECore/Tests/`.
- A new directory with reflected engine classes is added to `CI/meta_generator/reflection_targets.json` (`.claude/rules/reflection-module.md`).

## Subsystem guides

Most folders of `BECore/` have their own `CLAUDE.md`, named after the subsystem. `Lifecycle/` and `Device/` are described in `mobile/CLAUDE.md`. `Telemetry/`: the records an app sends to its makers, their piece format and consent.
