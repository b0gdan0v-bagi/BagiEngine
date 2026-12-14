# Control Module Guidelines

## Overview

The core of the external control API: a program or a model sends commands, the engine runs them on the main thread. This directory has no transport and no game knowledge. A transport (the WebSocket server of the `RemoteControl` module) feeds `ControlService::Post()`; modules above BECore register the methods (see "Methods"). Tools: `tools/control/CLAUDE.md`; fuzz targets: `tests/Fuzz/CLAUDE.md`.

| File | Purpose |
|------|---------|
| `ControlService` | Thread-safe FIFO queue of requests, handler table, barrier, deferred answers, push events. One instance: `CoreManager::GetControlService()` |
| `ControlCall` | One request being handled: `Params()` (a `JsonView`), `Reply()`, `Fail()`, `DeferFrames()` |
| `ControlClient` | Who posts a request: a connection or a named part of the program (`Post()`, `call.GetClient()`, `client_hello`; `.claude/rules/control-activity.md`) |
| `ControlActivity` | The journal of connects, names and answered calls that act (`service.Activity()`; same rule file) |
| `ControlParams` | Checked readers of a call's params (`FindParam`, `GetParamString` / `Int` / `Number` / `Bool`): a wrong type or an absent key is nothing, a number is finite |
| `ControlLog` | Totals of warnings and errors and the last lines of Warning and above, from `LogEvent` (`service.Log()`; `log_*` methods) |
| `ControlRoots` | The roots of a service: named providers of a `TypedRef` (`game` is the active game) that the by-name methods reach; names are never interned; `allowInterning` (default off) lets a write intern client text |
| `ReflectionControl` | `RegisterReflectionControl()`: the by-name methods, called by `RegisterControlBuiltins` |
| `EventControl` | `RegisterEventControl()`, called by `RegisterReflectionControl`: the global events by type name, a client emits only what opted in; contract in `EventControl.h` |
| `SchemaExport` | The type registry as JSON; pure over a `TypeRegistry`; its rules: `Reflection/CLAUDE.md`, "Schema export" |
| `ControlBuiltins` | `RegisterControlBuiltins()`; its and `EventControl`'s answers: `ControlBuiltinAnswers.h` |
| `ControlClock` | Reflected clock (`frame`, `totalTime`, ...); the parent of every answer that carries it |
| `ControlSettings`, `ControlIdleExit` | `ResolveControlSettings()`: flags over `ApplicationConfig`; idle quit (`control-startup.md`) |
| `ControlTypes.h` | `ControlError`, `ControlErrors::k*` (error codes), `ControlReplyFn`, `ControlServerStatus`, `ControlMethodInfo` (what a module says about a method) |
| `ControlEnvelope.h` | The envelopes as reflected structs (`ControlOkEnvelope`, ...); `id`, `result` and `data` are payloads; a `JsonWriter` failure is the error `ControlCall` answers or `Publish` drops |
| `JsonWriter` | Streaming JSON writer into a caller's `String`: no DOM, no allocation beyond its growth; doubles by `JsonDoubleText` (Grisu2, not always the shortest) |
| `JsonPayload` | The reflected leaf of a foreign JSON value in an answer (`Streamed`, `Text`) |
| `JsonStreamSerializer` | `ISerializer` into a `JsonWriter` (the result of `call_method`, the data of an event push): the shapes of `Reflection/CLAUDE.md`, "JSON shapes of the reflection pair", members in write order |
| `JsonTape`, `JsonView` | One-pass tokenizer of a JSON text into a reused buffer, and the checked read-only cursor over it; the text is borrowed (`.claude/rules/json-tape.md`) |
| `JsonDeserializer` | `IDeserializer` that walks a tape (`Load(text)`, `Load(tape)`, `Load(JsonView)`), always strict, with findings (`.claude/rules/json-tape.md`) |
| `JsonViewOps` | `JsonEquals`, `WriteJson(writer, view)`, `WriteJsonSorted` (keys in byte order), `FindJsonPointer(view, ..)` |
| `JsonMemberMap` | An object as sorted keys and the text of each value (unknown keys kept and written back); never a hot path |

## Protocol

JSON text, one message per request.

```
request   {"id": 1, "method": "perform_action", "params": {...}}     id: integer or string, required; params: object, optional
response  {"id": 1, "ok": true,  "result": {...}}
          {"id": 1, "ok": false, "error": {"code": "illegal_action", "message": "..."}}
push      {"event": "state_changed", "data": {"game": "Stress", "version": 12, "state": {...}}}
```

Error codes are strings and part of the protocol (`ControlErrors`): `parse_error`, `invalid_request`, `invalid_params`, `unknown_method`, `request_too_large`, `internal_error`, `shutting_down`, `manual_clock`, `no_client`. A method adds its own (`illegal_action`, ...); the by-name methods add `unknown_root`, `no_object`, `unknown_type` and the codes of `Reflection/CLAUDE.md`, "Reflection methods". An unparsable request gets `"id": null`. `ping` reports `ControlService::kProtocolVersion`; change it when the format changes incompatibly.

`state_changed` (`GameControl`, `Games/CLAUDE.md`) is sent at the end of the frame in which the state version of the active game moved, whoever moved it; `data` is what `get_state` answers (`state` is left out when the game cannot give it). `log` (one per new warning or error line while `log_subscribe` is on) is the other push. An event reached by `subscribe_event {event}` is pushed as `{"event": <type name>, "data": <its fields>}` to every client (the transport broadcasts), one of an object (`{root, path}`) as `{"event": "object_event", "data": {"data": <fields>, "event": <member>, "path": <object path>, "root": <root>}}`. A closed connection's subscription ends at the frame end, and so does one of an object that died, **silently** (a push would reach every client); a subscribe again, once the root names another object, rebinds it.

## Frame and threads

- Only `Post()` and the opening and closing of clients are thread-safe. `Post()` tapes the text on the posting thread (`JsonTape`, no DOM) and queues the request; everything else (`RegisterHandler`, `Drain`, `EndFrame`, `Publish`, `Shutdown`, the handlers, the reply and the event sink) belongs to the main thread.
- `CoreManager::OnGameCycle` calls `Drain()` as stage **1b**: after input, before `TaskManager::Update`. A command therefore sees this frame's input and what it changes is seen by this frame's logic and render. `Application::RunFrame` calls `EndFrame()` after the present.
- A `Request` and a `ControlCall` are `BE_POOLED` (made on the posting thread, freed on the main one). `id` is the raw text of the request's own id (echoed as written) and `params` a `JsonView`, both into the request's recycled `RequestBuffers`.
- Requests run in the order they were posted (per posting thread). Do not use `TaskManager` for commands: its main-thread queue is a priority queue and does not keep the order of equal priorities.
- The handler table, the event sink and the hooks hold `MoveOnlyFunction`s. The handler that runs is moved out of its entry for the call and goes back after it unless the call replaced or removed it: a handler may do both, even to its own name, and its capture must outlive the call that is using it. A frame end hook is held the same way.
- A handler ends in exactly one of `Reply()`, `Fail()`, `DeferFrames()`; one that does none gets `internal_error` and an error log line.
- `DeferFrames(n, done)` answers later: `done` runs at the end of the frame in which the counter (starting at `n`, at least 1) reaches zero. `DeferFrames(n, secondsPerFrame, done)` also says how long each frame lasts, which only the manual clock uses (negative or not a number is zero; the default is `kDefaultStepSeconds`). While a call is deferred it is a **barrier**: the requests behind it wait, so a pipelined `step` + `get_state` gives the state after the step. A method registered with `bypassBarrier` (`quit`) still runs, but cannot defer itself.
- `SetFrameEndHook(name, hook)` runs `hook` at every `EndFrame()`, before a deferred call completes. A hook that sets another one is fine: the new one runs in the same frame.
- `SetCallGate(name, gate)` is asked before every handler, a nested call of a `batch` too; an error refuses the call (journaled, the handler does not run). `SetClientEndHook(name, hook)` runs in `Drain()` when a connection's end is delivered, before the requests behind it, never for a local client. Both are replaced by name, run on the main thread and post and run no calls.
- `Shutdown()` (from `OnApplicationDeinit`) answers everything queued or deferred with `shutting_down`; a request posted later is answered at once on the posting thread. Stop the transport before it.
- No `ASSERT` / `EXPECT` / `FATALERROR` on client data: a bad request is an error response, not an engine bug.
- Method names live in a `HashMap<String, ...>`, not in `PoolString`: a client must not be able to grow the pool.

## JSON rules

- **A handler reads `call.Params()`** (a `JsonView` into the request's tape) with `ControlParams.h`: every read is checked, a number must be finite (`1e999` reads as nothing, so the handler answers `invalid_params`). A reflected type is read with `JsonDeserializer::Load(view)`.
- Keep the 1 MiB request limit (`ControlService::kMaxRequestBytes`) at every transport. A request nested deeper than `kMaxRequestDepth` (128) is `invalid_request` with `id: null` (`IsJsonNestedDeeperThan` runs before the tape, whose own limit is 256 and a `parse_error`).
- **JSON is written with `JsonWriter`.** A document that is passed on or kept is text (`JsonMemberMap` for unknown keys written back, `WriteJsonSorted` for keys in byte order) and is read through a `JsonTape`. A type with no native writer (a field with only `Serialize`) goes through `WriteSerializedMember` / `WriteSerializedObject`: `Serialize` into a `JsonStreamSerializer`, taped and written sorted; it allocates, so it is never a hot path.
- A plain answer is a reflected struct of arena types and `TextView`s, a local of the handler or of `done`, `call.ReplyObject(answer)` (`Reflection/CLAUDE.md`, "Answers on the scratch arena"); an answer with the clock derives `ControlClock`. A foreign JSON value in it (the client's `id`, a game's document) is a `JsonPayload` member, by holder: `Streamed` for a game's document written straight into the writer (a failing callback answers its `ControlError` with `JsonWriter::Fail`), `Text` for ready text.
- Write a message with `JsonWriter` into a `String` that lives as a member (it keeps its capacity, so the second message allocates nothing); a reflected value writes itself with `value.WriteJson(writer)`. A hand-written object writes its keys in **alphabetical (byte) order** (`id`, `ok`, `result`): clients may rely on it. `Reply` and `Publish` take a writer callback; `TryReply` is for a writer that can fail (its error answers, nothing is sent).
- The `const String&` a `ControlReplyFn` gets is valid for the call only (the service writes every reply into one scratch): a reply function that keeps the text copies it.

## Manual clock and `step`

`step {"frames": N, "dt": seconds}` is a deferred call: it answers when `N` frames (1 to `kMaxStepFrames`, default 1) have ended, with the clock as `status` reports it (`frame`, `totalTime`, `deltaTime`, `fixedDeltaTime`). `dt` is 0 to `Time::kMaxFrameTime` (default 1/60). Both are client data: out of range, fractional, mistyped or `null` is `invalid_params`.

The two clocks differ in who runs the frames:

| | Real clock (default) | Manual clock (`--manual-clock`) |
|---|---|---|
| Frames | run all the time; `Time::Tick` measures them | run only while the pause has a step due (`GamePause::IsStepDue()`, which `ControlService::IsStepDue()` mirrors); `Time::Advance(step seconds)` sets their length |
| `step` | waits for `N` frames; `dt` is ignored (a game that is **paused** makes `N` stepped frames of `dt`) | makes `N` frames of `dt` seconds, then answers |
| Between steps | | `Application::RunFrame` calls `CoreManager::OnIdleCycle`: input, `Drain()`, then `WaitForRequests` (up to 8 ms, woken by `Post`; not on the web). The window stays alive and `quit` still works |

While a step runs it is the barrier too (`quit` still ends it). A call that defers frames for another reason (`screenshot`: one frame of `dt` 0) uses the same machinery, so the next frame runs and its `EndFrame()` counts it down.

**The manual clock is a pause** (`CoreManager::GetPause()`, `Time/GamePause.h`). How a deferred call requests its frames, a `step` on a paused real clock (`N + 1` frames), the `pause` / `resume` answers and what a **held** frame runs: `.claude/rules/control-clock.md`.

What the manual clock means for a client:

- Game time and the frame number stand still between steps. A request that changes the state (`perform_action`, `reset`) applies at once, but the scene reacts (logic, render, the `state_changed` push) in the next frame: send a `step` after it.
- Tasks, animations and fixed updates also move only with steps; `dt` 0 makes frames in which nothing moves.

## Starting the API

Off by default (`--control`, `control="true"`); the command line beats the attribute. Flags, config and status: `.claude/rules/control-startup.md`. A web Debug page dials a bridge instead: `.claude/rules/control-web-link.md`.

## Methods

| Where | Methods |
|-------|---------|
| `BECore/Control/ControlBuiltins` | `client_hello` (`{name}` to `{id, name}`; `no_client`), `ping`, `status` (the clock, `manualClock`, `paused`, `log` totals, `runMode`, `playState`, `timeScale`, `window`), `step`, `pause` / `resume` (`{paused}`; see "Manual clock and `step`"), `list_methods`, `log_mark`, `log_since`, `log_subscribe`, `batch` (shapes, limits and traps: `.claude/rules/control-qa-api.md`), `quit` |
| `BECore/Control/PlayControl` | `play`, `stop` (to `{playState}`; `not_editor` in the Game mode), `set_time_scale` (`{scale}` to `{timeScale}`; `manual_clock`); contract: `PlayControl.h` |
| `BECore/Control/ControlWindow` | `set_window` (`{width, height, density?, userScale?, safeArea?}` on a headless window, answered after a frame; `not_headless` on a real one) and the `window` object of `status`; `.claude/rules/control-window-api.md` |
| `SDL/CoreSDL/SDLScreenshot` | `screenshot` (`{maxSize}` to `{width, height, png_base64}`; `capture_failed` where the renderer cannot capture; `SDL/CLAUDE.md`) |
| `BECore/UI/UIControl` | `ui_tree` (the active scene's canvases, rects, findings), `ui_click` (`{name, canvas?, at?}`: a real click; `at` sets a slider), `ui_type` (`{name?, canvas?, clear?, text?, keys?}`: into a text field); codes in the rule file (`.claude/rules/ui-control-api.md`) |
| `BECore/Scene/Scene*Control` | `scene_*` (the active scene; `.claude/rules/control-scene-api.md`) |
| `BECore/Input/InputControl` | `click_at` (`{x, y, space?, button?, which?}`; `Input/CLAUDE.md`), `wheel_at` (`{x, y, dx?, dy?, flipped?, which?}`: a wheel event at an output pixel to `{consumed, x, y}`) |
| `BECore/Input/ImGuiInputControl` | `imgui_input` (`{events, space?}`: events into `ImGuiIO`), `imgui_find` (`{label?, id?, window?, kind?, ...}` to the matches with rects in output pixels; no filter lists the windows); `Input/CLAUDE.md`, `.claude/rules/control-imgui-api.md` |
| `BECore/Clipboard/ClipboardControl` | `clipboard_set` (`{text}` to `{ok}`), `clipboard_get` (to `{status, text}`; `clipboard_timeout`), `clipboard_paste` (the `PasteEvent`); `Clipboard/CLAUDE.md` |
| `BECore/Profiler/ProfilerControl` | `frame_stats` (`{frames?}`: the last frames, oldest first), `profiler_dump` (`{path?}`: the Chrome trace; `not_recording` unless `--trace=` or `--profiler=chrome`), `zone_allocs` (`{top?, reset?}`), `memory_stats` (`{sort?, frames?, reset?}`: arenas, pools, the allocation tree); `Profiler/CLAUDE.md` |
| `BECore/PoolString/PoolStringsControl` | `pool_strings`; `PoolString/CLAUDE.md`, "Control method" |
| `BECore/Control/ReflectionControl` | `get_property` (`{root, path}`), `set_property` (`{root, path, value}`), `call_method` (`{root, method, arguments?}`) over a root; `list_types` (`{base?, recursive?, creatable?}`), `describe_type` (`{name}`), `schema`; shapes and codes in `Reflection/CLAUDE.md`, "Reflection methods" |
| `BECore/Control/EventControl` | `subscribe_event`, `unsubscribe_event` (`unknown_event`, `not_dispatchable`), `emit_event` (`bad_fields`, `interning`, `unknown_root`): a global event by `{event}`, an event of an object by `{root, path}` (`path` ends at the member, objects held by value before it, else `not_found`); both together is `invalid_params`; a payload only with `kClientEmittable`, else `not_emittable`; `schema` lists the global events, `describe_type` the members (`allEvents`) |
| `BECore/FileSystem/FileWatchControl` | `files_rescan` (to `{changes}`), `files_apply` (`{paths?}` to `{applied}`); codes `not_watching`, `invalid_params`; `FileSystem/CLAUDE.md` |
| `BECore/Widgets/EditorStateControl` | `editor_state` (to `{anyDirty, documents}`); code `not_editor` in the Game mode; `.claude/rules/control-editor-api.md` |
| `BECore/Widgets/DocumentControl` | `doc_list`, `doc_open`, `doc_get`, `doc_set`, `doc_snapshot`, `doc_save` (content files as documents; Editor mode; `.claude/rules/control-document-api.md`) |
| `BECore/Widgets/ContentValidateControl` | `content_validate` (`control-validate-api.md`) |
| `BECore/Audio/AudioControl` | `audio_state`, `audio_set`; `Audio/CLAUDE.md` |
| `BECore/Bindings/BindingsControl` | `bindings_state`; `Bindings/CLAUDE.md` |
| `BECore/Resource/AssetControl` | `asset_stats`; `Resource/CLAUDE.md` |
| `Physics/Physics*Control` | `physics_debug_draw`, `physics_pause`, `physics_step`; `Physics/CLAUDE.md` |
| `LuauHost/ScriptControl` | `script_*`; `LuauHost/CLAUDE.md`, "Control methods" |
| `BECore/Tutorial/TutorialControl` | `tutorial_state`, `tutorial_start` (`{id, replay?}`), `tutorial_advance`, `tutorial_skip`; `Tutorial/CLAUDE.md` |
| `BECore/Values/Explain/ValueExplainControl` | `explain_value` (`{root, path, context?}`; `Values/Explain/CLAUDE.md`) |
| `Widgets/AgentChat/AgentChatSession` (editor) | `agentchat_poll`, `_delta`, `_tool`, `_done` (the sidecar's pull and reports), `agentchat_send`, `_stop`, `_clear`, `agentchat_state`; `Widgets/AgentChat/CLAUDE.md` |
| `Games/GameControl` | `list_games`, `switch_game`, `reset`, `get_state`, `list_actions`, `perform_action`, `set_state`, `run_until`, `record_start`, `record_stop`, `replay` (`Games/CLAUDE.md`; shape of `run_until`: `.claude/rules/control-qa-api.md`) |

Game methods describe what `GameControl` reads; `perform_action` and `set_state` parameters are the game's.

## Adding a method

1. Write a handler `void(ControlCall&)` in the module that owns the behaviour (BECore only for things that need nothing above it).
2. Read `call.Params()` with `ControlParams.h`; answer with `call.Reply(writer)` (a `JsonWriter` callback, keys alphabetical), `call.ReplyObject(answer)` or `call.Fail(code, message)`. For an answer that needs frames to pass (step, screenshot) use `call.DeferFrames(...)`.
3. Register it with `CoreManager::GetControlService().RegisterHandler("name", handler)` where the owning module starts up (registering again replaces the handler). A method that lasts shorter than the service is taken away by `UnregisterHandler("name")`, its description too.
4. Describe it with `DescribeMethod("name", {summary, params})` beside the registration, so `list_methods` and the editor's console can offer and complete it. For people only, never checked against the handler; a method without one still runs. A method that acts on nothing sets `quiet`, which keeps it out of the activity journal.
5. Test it with a `ControlService` of its own, no transport (`tests/BECore/ControlServiceTest.cpp` is the pattern; the transport's tests: `RemoteControl/CLAUDE.md`).
6. Write the method and its codes into the protocol description of the owning module.

An object a client may read or write by name is offered as a root: `service.Roots().Register("name", {provider})` where the owning module starts up (`RegisterGameControl` registers `game`). The provider is called on every request and its `TypedRef` is not kept past the handler.
