# Control Module Guidelines

## Overview

The core of the external control API: a program or a model sends commands, the engine runs them on the main thread. No transport and no app knowledge here. A transport (the `RemoteControl` module) feeds `ControlService::Post()`; modules register the methods (see "Methods"). Tools: `tools/control/CLAUDE.md`; fuzz targets: `tests/Fuzz/CLAUDE.md`.

One service: `CoreManager::GetControlService()`. Not to be guessed from the names:

- **`ControlRoots`** are the named objects the by-name methods reach (`app` is the active app). Names are never interned (`allowInterning`, default off).
- **`ControlJobs`** (`service.Jobs()`): long operations an agent follows. A panel model registers an `IControlJobKind`; `Adopt` makes a job only for an operation the call itself started.
- Clients (`ControlClient`), the journal of calls that act (`service.Activity()`) and what they touched (`Touches()` nodes, `FileTouches()` files): `.claude/rules/control-activity.md`.

## An agent does what a person does

Whatever a person can do, in the editor or in an app, an agent can do too, through a control method or an MCP tool: a gap is a defect. The one exception is the border: the person's accounts (signing in, spending their money), issuing and revoking tokens, the terminal (and anything else that runs a program the caller names), the program's update of itself and the person's consent to keep agent changes without asking. That something starts a program, ends the editor or needs a dialog is no reason to refuse it: a dialog takes its path as an argument. The editor's command table and panels hold the line in `.claude/rules/control-editor-api.md`, "What an agent may run".

## Protocol

JSON text, one message per request.

```
request   {"id": 1, "method": "perform_action", "params": {...}}     id: integer or string, required; params: object, optional
response  {"id": 1, "ok": true,  "result": {...}}
          {"id": 1, "ok": false, "error": {"code": "illegal_action", "message": "..."}}
push      {"event": "state_changed", "data": {"app": "Stress", "version": 12, "state": {...}}}
```

The `id` is echoed as written; an unparsable request gets `"id": null`. Error codes are strings and part of the protocol (`ControlErrors`); a method adds its own. A response too large for the send queue of its connection comes as `response_too_large`: the call ran, so ask again for less rather than repeat an action. `ping` reports `ControlService::kProtocolVersion`: bump it on an incompatible format (version 2 renamed the game words of version 1 to app).

`state_changed` (`Apps/CLAUDE.md`) is sent at the end of the frame in which the state version of the active app moved, whoever moved it; `data` is what `get_state` answers. A subscribed global event is pushed as `{"event": <type name>, "data": <its fields>}`, an event of an object as `{"event": "object_event", "data": {"data", "event", "path", "root"}}`, both to every client. A subscription of a dead object ends **silently** (`EventControl.h`).

## Frame and threads

- Only `Post()` and the opening and closing of clients are thread-safe. `Post()` tapes the text on the posting thread and queues it; everything else belongs to the main thread.
- Behind the service, `ControlDeferred` holds the calls that wait (deferred and parked) and `ControlStepClock` the manual clock and the pause it asks for frames.
- `CoreManager::OnGameCycle` calls `Drain()` as stage **1b**: after input, before `TaskManager::Update`, so a command sees this frame's input and this frame's logic and render see what it changed. `Application::RunFrame` calls `EndFrame()` after the present.
- Requests run in the order they were posted (per posting thread). Not `TaskManager` for commands: its queue does not keep the order of equal priorities.
- A handler ends in exactly one of `Reply()`, `Fail()`, `DeferFrames()`, `Park()`, and may replace or remove itself (so may a frame end hook): its capture outlives the call.
- **`DeferFrames` is a barrier:** the requests behind it wait, so a pipelined `step` + `get_state` gives the state after the step. A method registered with `bypassBarrier` (`quit`) still runs, but cannot defer itself.
- **`Park(maxSeconds, ready, done)`** waits for `ready()` or the wall-clock limit **without being a barrier**, so its answer may follow later ones (the `id` ties it): the one exception to the order. `CanPark()` is false in a `batch` call.
- Stop the transport before `Shutdown()`, which answers everything pending with `shutting_down`.
- A lookup by client text never interns, so a client cannot grow the `PoolString` pool.
- **`SetActingCallWatch`** brackets each run (the handler, then every continuation of a deferred or parked call) of an outermost call of a client that runs a method not described `quiet` (the editor's restore points): a new method that only reads is described `quiet`, or each call of it costs a scan of the project.
- **`ControlActingRunBeganEvent` / `EndedEvent`** (`ControlRunEvents.h`) bracket every run of acting code, with a client or without, so a module sets aside state no call may see or take over (the editor's open drags). Around each run and not the outermost call: a `batch` may write and then switch the scene, which meets that state again. A method that only reads is described `quiet`, or it reads with that state set aside.

## JSON rules

- No `ASSERT` / `EXPECT` / `FATALERROR` on client data: a bad request is an error response, not an engine bug.
- **A handler reads `call.Params()`** (a `JsonView` into the request's tape) with `ControlParams.h`: a wrong type or an absent key is nothing, and a number must be finite (`1e999` reads as nothing, so the handler answers `invalid_params`). A reflected type is read with `JsonDeserializer::Load(view)`.
- **A member that may be left out** is read with `ReadOptionalParam<T>` or `ReadParamInt`: absent and `null` both mean left out, another type is refused. `ReadParamCount` predates the rule and refuses `null`.
- Every transport keeps the request limit (`ControlService::kMaxRequestBytes`). Nesting past `kMaxRequestDepth` is refused before the tape, because handling recurses once per level.
- There is no DOM: **JSON is written with `JsonWriter`** and read through a `JsonTape` (`.claude/rules/json-tape.md`). A document that is passed on or kept is text (`WriteJsonSorted`, or `JsonMemberMap`: unknown keys are kept and written back; never a hot path). A type with only `Serialize` goes through `WriteSerializedMember` / `WriteSerializedObject` (it allocates, never a hot path).
- `JsonStreamSerializer` (the result of `call_method`, the data of an event push) and `JsonDeserializer` are one format: `Reflection/CLAUDE.md`, "JSON shapes of the reflection pair"; members come in write order. The type registry as JSON (`SchemaExport`): same file, "Schema export".
- A plain answer is a reflected struct of arena types and `TextView`s, a local of the handler or of `done`, passed to `call.ReplyObject(answer)` (`Reflection/CLAUDE.md`, "Answers on the scratch arena"); an answer with the clock derives `ControlClock`. A foreign JSON value in it (the client's `id`, an app's document) is a `JsonPayload` member: `Streamed` for a document written straight into the writer, `Text` for ready text.
- A hand-written object writes its keys in **alphabetical (byte) order** (`id`, `ok`, `result`): clients may rely on it.
- The `const String&` a `ControlReplyFn` gets is valid for the call only: a reply function that keeps the text copies it.

## Manual clock and `step`

`step {"frames": N, "dt": seconds}` is a deferred call: it answers when `N` frames (1 to `kMaxStepFrames`, default 1) have ended, with the clock as `status` reports it and `paused`, whether the app is held afterwards. `dt` is 0 to `Time::kMaxFrameTime` (default 1/60). Both are client data: out of range, fractional, mistyped or `null` is `invalid_params`.

| | Real clock (default) | Manual clock (`--manual-clock`) |
|---|---|---|
| Frames | run all the time; `Time::Tick` measures them | run only while the pause has a step due; `Time::Advance` sets their length |
| `step` | waits for `N` frames; `dt` is ignored (an app that is **paused** makes `N` stepped frames of `dt`) | makes `N` frames of `dt` seconds, then answers |
| Between steps | | the idle cycle: input, `Drain()`, a short wait for requests. The window stays alive and `quit` still works |

A call that defers frames for another reason (`screenshot`: one frame of `dt` 0) uses the same machinery.

**A headless run does not paint its stepped frames:** one is updated, laid out and counted as ever, but the software renderer rasterises nothing into the window, since nobody sees it (`SDL/CLAUDE.md`, "Headless and screenshots"). A `screenshot` draws its own frame, so no client has to do anything; `--draw-steps` paints every step.

**A run that draws no 3D says so,** since its pictures look finished: `status` answers `renderer` (the backend's class) and `draws3D`, and `play`, `screenshot` and `viewport_screenshot` carry `note` while the active scene shows a mesh, a model or a particle emitter that renderer cannot draw.

**The manual clock is a pause** (`CoreManager::GetPause()`, `Time/PlayPause.h`). How a deferred call requests its frames, a `step` on a paused real clock, the `pause` / `resume` answers and what a **held** frame runs: `.claude/rules/control-clock.md`.

For a client of the manual clock, game time and the frame number stand still between steps:

- A request that changes the state (`perform_action`, `reset`) applies at once, but the scene reacts (logic, render, the `state_changed` push) in the next frame: send a `step` after it.
- Tasks, animations and fixed updates also move only with steps; `dt` 0 makes frames in which nothing moves.

## Script errors and warnings in the answers

A method described with `movesApp` (the app may have run by its answer) answers with `scriptErrors` / `moreScriptErrors` and `scriptWarnings` / `moreScriptWarnings` (a script's `warn`, the module's own warnings) when its client has not yet been told of such a line: `ControlScriptErrors.h`. So a client needs no `log_since` after each step. Only an error stops a call that waits for frames (`input_play`). The module that runs scripts names its log category (`SetScriptErrorCategory`), since BECore names no module. A refused call and a read carry none and take none; a call nested in a `batch` leaves them to the batch's answer.

## Starting the API

Off by default (`--control`, `control="true"`); the command line beats the attribute. A release build of an app that did not declare `CONTROL_SERVER` (a game) refuses the flag, the attribute and the start request (`Control API: not available in this build`); Debug and editor builds serve it (`cmake/CLAUDE.md`, "The control server"). The other flags (`--headless` too), config and status: `.claude/rules/control-startup.md`. A web Debug page dials a bridge instead: `.claude/rules/control-web-link.md`.

## Methods

Params, answers and codes are in the file each row names (a rule is in `.claude/rules/`; a path with no module is under `BECore/`).

| Registered in | Methods |
|---------------|---------|
| `Control/ControlBuiltins` | `client_hello` (`control-activity.md`), `ping`, `status` (`ControlStatusAnswer`), `step`, `pause` / `resume`, `list_methods`, `quit`, `log_mark`, `log_since`, `log_subscribe`, `batch` (the last four: `control-qa-api.md`) |
| `Control/ControlJobsControl` | `job_status`, `job_cancel`, `job_list`; `control-jobs-api.md` |
| `Scenario/ScenarioControl` | `scenario_list`, `scenario_write`, `scenario_run`; `control-scenario-api.md` |
| `Control/PlayControl` | `play`, `stop`, `set_time_scale`; `PlayControl.h` |
| `Control/ControlWindow` | `set_window` and the `window` object of `status`; `control-window-api.md` |
| `SDL/CoreSDL/SDLScreenshot` | `screenshot`; `SDLScreenshot.h` |
| `UI/UIControl` | `ui_tree`, `ui_click` (a real click), `ui_type`, `ui_back`; `ui-control-api.md` |
| `Scene/Scene*Control` | `scene_*` (the active scene); `control-scene-api.md` |
| `Input/InputControl` | `click_at`, `wheel_at`; `Input/CLAUDE.md` |
| `Input/InputMapControl` | `key_down`, `key_up`, `input_action`, `mouse_move`, `input_state`; `InputMapControl.h` |
| `Input/InputSequenceControl` | `input_play`; `InputSequenceControl.h` |
| `Input/ImGuiInputControl` | `imgui_input`, `imgui_find`; `control-imgui-api.md` |
| `Clipboard/ClipboardControl` | `clipboard_set`, `clipboard_get`, `clipboard_paste`; `Clipboard/CLAUDE.md` |
| `Profiler/ProfilerControl` | `frame_stats`, `profiler_dump`, `zone_allocs`, `memory_stats`; `ProfilerControl.h` |
| `PoolString/PoolStringsControl` | `pool_strings`; `PoolString/CLAUDE.md`, "Control method" |
| `Control/ReflectionControl` | `get_property`, `set_property`, `call_method` over a root, `list_types` (`{base?, recursive?, creatable?, query?, limit?, fields?}`), `describe_type` (`{name, fields?}`), `schema`; `Reflection/CLAUDE.md`, "Reflection methods" |
| `Control/EventControl` | `subscribe_event`, `unsubscribe_event`, `emit_event`; `EventControl.h`, `reflection-events.md`. `schema` lists the global events |
| `FileSystem/FileWatchControl` | `files_rescan`, `files_apply`; `FileWatchControl.h` |
| `FileSystem/ProjectNotesControl` | `project_notes`, `project_note_write`; `control-editor-api.md` |
| `Widgets/EditorStateControl` | `editor_state`; `control-editor-api.md` |
| `Widgets/DocumentControl` | `doc_list`, `doc_open`, `doc_get`, `doc_set`, `doc_snapshot`, `doc_save`; `control-document-api.md` |
| `Widgets/ContentValidateControl` | `content_validate`; `control-validate-api.md` |
| `Audio/AudioControl` | `audio_state`, `audio_set`; `Audio/CLAUDE.md` |
| `Renderer/Render3D/RenderQualityControl` | `render_quality_state`, `render_quality_set`; `RenderQualityControl.h` |
| `Bindings/BindingsControl` | `bindings_state`; `Bindings/CLAUDE.md` |
| `Resource/AssetControl` | `asset_stats`; `Resource/CLAUDE.md` |
| `Physics/Physics*Control` | `physics_debug_draw`, `physics_pause`, `physics_step`; `Physics/CLAUDE.md`. `walk_to`: `control-scenario-api.md` |
| `LuauHost/ScriptControl` | `script_*`; `LuauHost/CLAUDE.md`, "Control methods" |
| `Tutorial/TutorialControl` | `tutorial_state`, `tutorial_start`, `tutorial_advance`, `tutorial_skip`; `Tutorial/CLAUDE.md` |
| `Values/Explain/ValueExplainControl` | `explain_value`; `Values/Explain/CLAUDE.md` |
| `Values/Sheet/SheetControl` | `sheet_read`, `sheet_export`; `Values/Sheet/CLAUDE.md` |
| `Widgets/Feedback/ProjectHistoryControl` | `project_history`, `project_restore`; `control-editor-api.md` |
| `Widgets/EditorLayout/EditorCommandControl` | `editor_commands`, `editor_command`; `control-editor-api.md` |
| `Widgets/PanelAssets/PanelRootControl` | `editor_panels`, `editor_panel_set`: a panel's model by its asset, no root; `control-editor-api.md` |
| `Apps/AppControl` | `list_apps`, `switch_app`, `reset`, `get_state`, `list_actions`, `perform_action`, `set_state`, `run_until`, `record_start`, `record_stop`, `replay`; `Apps/CLAUDE.md`, `run_until`: `control-qa-api.md`. The params of `perform_action` and `set_state` are the app's |
| `Apps/StateDumpControl` | `state_dump`, `state_load`; `Dump/CLAUDE.md`, "Control methods" |

## Adding a method

1. Write a handler `void(ControlCall&)` in the module that owns the behaviour (BECore only for things that need nothing above it).
2. Read the params ("JSON rules"); answer with `call.Reply(writer)`, `call.ReplyObject(answer)` or `call.Fail(code, message)`; an answer that needs frames to pass uses `call.DeferFrames(...)`.
3. Register it with `RegisterHandler("name", handler)` where the owning module starts up. A method that lasts shorter than the service is taken away by `UnregisterHandler("name")`.
4. Describe it with `DescribeMethod("name", {summary, params})` beside the registration, for `list_methods` and the console; never checked against the handler. A method that acts on nothing sets `quiet`, which keeps it out of the activity journal (a call whose params make it only a read says so itself, `ControlCall::MarkQuiet`); one after which the app may have run sets `movesApp`.
5. Test it with a `ControlService` of its own, no transport (`tests/BECore/ControlServiceTest.cpp` is the pattern; the transport's tests: `RemoteControl/CLAUDE.md`).
6. Write the method and its codes into the owning module's protocol description.
7. A method that changes a content file calls `service.ReportFileTouch(path)` once that is done.
8. Add its row to `tests/BECore/ControlMethodRulesTest.cpp`: what another client gets while an edit group is open, and whether a recording writes it. A method with no row fails the test; one that writes what a group addresses belongs in the gate (`Scene/SceneControlGroup.cpp`).

An object a client may read or write by name is offered as a root: `service.Roots().Register("name", {provider})` where the owning module starts up. The provider is called on every request and its `TypedRef` is not kept past the handler.
