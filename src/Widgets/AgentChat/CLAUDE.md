# Agent Chat

## Overview

The editor's chat with an agent that edits the content of the game (scene, assets) through the control API. The agent is not in the editor: a Python **sidecar** (`tools/agentchat/`, a client of the control API named `agentchat`) talks to a model and reports the conversation back. The editor holds the conversation and shows it; it knows no model. Editor only.

| File | Purpose |
|------|---------|
| `AgentChatSession.{h,cpp}` | The editor's side of the contract, no ImGui: the conversation, one turn, the sidecar's last status, the control methods. `Singleton`: it outlives the panel |
| `AgentChatPanelModel.{h,cpp}` | The panel's model, no ImGui (source `chat`): the reflected `AgentChatPanelView` the asset binds, the commands |
| `AgentChatLaunch.{h,cpp}` | Start the sidecar: finds `tools/agentchat/agentchat_bridge.py` of the engine checkout among the content roots and starts it (the process is made by `ArtGen/ArtGenLaunch`, which takes any script) |
| `AgentChatSlots.{h,cpp}` | The slot `agentChatTranscript` (ImGui), a member of the model |
| `AgentChatAnswers.{h,cpp}` | The answers of the methods, reflected structs written by the generated `WriteJson` (an empty `Optional` is an absent key; no DOM) |

## The contract

The sidecar **pulls**, as the art service does (`ArtGen/CLAUDE.md`, "The contract"): a message sent before the sidecar connects is not lost, and the polls tell the editor the sidecar is alive. No push events (`Publish` is lost when nobody listens). Every method answers at once; a turn is never a deferred call. One turn at a time: `Queued` until a poll hands it over (`Running`), then `Done`, `Failed` or `Cancelled`.

| Method | Caller | Params | Answer |
|--------|--------|--------|--------|
| `agentchat_poll` (quiet) | sidecar, about every 0.25 s | `state` (`ready`, default / `busy` / `not_configured`), `backend`, `reason?`, `turn?` (the turn the sidecar runs, `0` none) | `request: {turn, text}` once, `cancel: turn` while a stop is asked, `reset: true` once after Clear (before the `request` of the same answer), `shutdown: true` once (`RequestSidecarStop`, the panel's Disconnect); `{}` when nothing |
| `agentchat_delta` (quiet) | sidecar | `turn, text` (appended to the assistant message) | `{stale}` |
| `agentchat_tool` (quiet) | sidecar | `turn, call` (the sidecar's id), `name`, `state` (`running` / `done` / `failed`), `summary?` | `{stale}` |
| `agentchat_done` (quiet) | sidecar | `turn, status` (`ok` / `failed` / `cancelled`), `error?` (kept with `failed`), `usage?` (`{inputTokens?, outputTokens?, costUsd?}`) | `{stale}` |
| `agentchat_send` | panel (the same `Send`), an agent, a test | `text` (1 to `kMaxMessageBytes` bytes) | `{turn, serviceConnected}`; `agentchat_busy`, `invalid_params` |
| `agentchat_stop` | panel, an agent, a test | none | `{}`; `agentchat_no_turn` |
| `agentchat_clear` | panel, a test | none | `{}`; `agentchat_busy` while a turn is in work |
| `agentchat_state` (quiet) | an agent, a test | none | `{service: {backend, connected, polls, reason, state}, turn: {error, id, state, usage?: {costUsd?, inputTokens?, outputTokens?}}, messages: [{role, text, tools: [{call, name, state, summary}]}]}` |

- **Stale.** A report whose `turn` is not the running one (an older turn, a turn that ended, a queued one) is `{"stale": true}` and changes nothing. A report with a missing `turn`, a bad `status` or tool `state` is `invalid_params`, checked before staleness.
- **Usage.** `usage` of `agentchat_done` is an object; a count is an integer of 0 or more, `costUsd` a finite number of 0 or more, each optional, an unknown key ignored, anything else (also a `null`) `invalid_params`. A stale report keeps none; a failed or cancelled turn keeps its own; `Send` and Clear drop it. `agentchat_state.turn.usage` has the members that were reported and is absent when none was (an empty object counts as none).
- **Stop.** A queued turn is cancelled at once; a running one when the sidecar, after it saw `cancel` in a poll, answers `agentchat_done` `cancelled`. Clear is refused while a turn is in work and keeps turn ids counting, so a late report of a cleared turn stays stale.
- **A silent sidecar.** After `kServiceTimeoutSeconds` without a poll the sidecar is gone: `connected` is false and a `Running` turn fails with "the sidecar went away". There is no timer: every method and the panel's frame call `Refresh()`. A `Queued` turn waits for the sidecar.
- **A restarted sidecar.** A poll with `turn` ends a `Running` turn with another id at once (`Failed`, "the sidecar restarted"), so a sidecar started again inside the silence timeout does not leave the turn until Stop. It is read before the poll's own hand-over, so the turn that poll starts is never the one it fails; the sidecar always sends it (`0` when idle). **Absent** means a sidecar that does not say: no check. A `turn` that is not an integer of 0 or more is `invalid_params` and the status is not stored.
- **The transcript.** The assistant message of a turn is made at its first delta or tool; a tool still `running` when the turn ends becomes `failed`. At most `kMaxMessages` messages (the oldest dropped whole), `kMaxToolsPerMessage` tools a message (more are ignored).
- **Client text** (`text`, `summary`, `name`, `call`, `reason`, `error`) is never interned and never a format string. It is cut to its named limit between UTF-8 characters, malformed bytes become U+FFFD and control characters are left out (a line break and a tab stay in message text and are a space in a one-line field); the assistant's text stops growing at `kMaxMessageBytes`. A sent text over the limit is refused, not cut.

## Lifetime and threads

The control API cannot drop a handler and the panel is re-created at every switch of the run mode, so the session registers the methods (`RegisterControl`, once per `ControlService`) and they capture it, never a widget. Before the panel exists the sidecar gets `unknown_method`. Main thread only. No method needs a frame: a conversation runs in `--editor --headless --manual-clock` with no `step`.

## The panel's model

- **The view** (`AgentChatPanelView`): `input` (the one-line field, written by the asset), `canSend` (text that is not only spaces, no turn in work), `canStop` (a turn in work), `canClear`, `hasMessages`, `queued` (the turn waits for a poll: no sidecar yet, or between two polls), the service line (`NotConnected`; `Starting`, while a sidecar the panel started has not polled yet; else what the last poll said: `Ready`, `Busy`, `NotConfigured`) with its text, `canStart` / `canDisconnect` and the texts around Start (`startTip`, `controlFailed`, `bridgeError`, `byHandText` with `hasByHand`), `canAttach` (a node is selected, no turn in work), `canRevert`, `usageText` with `hasUsage` ("Last turn: 120 tokens in, 34 out, $0.0123", the members that were reported) and `version`, the session's. The fields are made again only when the session's version, the line, the control status or port moved, or after a start or an error (`_stale`), so a steady frame allocates nothing; the line follows the timeout, which no version marks.
- **Commands** `agentChat.send|stop|clear|service|attachSelection|revert` run only while the panel is open (not rebindable, no chord; `view.agentChat` shows the panel, rebindable). Send with no sidecar connected queues the message. A refusal of the session (a turn in work) is a warning toast.
- **Start** (`agentChat.service`, the literal argument `start`) is the Generate panel's: with the control API off it asks for it (`StartControlServerRequestEvent`) and the next `Update` that sees it listening starts the sidecar, once, with `--port N --exit-with-editor --log agentchat-bridge.log` (the editor's user folder; `EnginePython()`). The line says `Starting` for `kBridgeStartSeconds` or until the first poll; a sidecar that did not poll in time, or one that could not be started, shows the by-hand line (the log's name, or the error). **Disconnect** (`disconnect`) is `RequestSidecarStop`: the next poll answers `shutdown` and a turn running fails with "the sidecar was stopped". What Start does outside the process is replaceable by `AgentChatPanelServices` (a test starts nothing).
- **Attach selection** (`agentChat.attachSelection`) reads `ISceneEditorHost::ReadSelection()` through `SceneEditorHostRegistry` when the button is pressed (never kept) and appends ` [selected: <path>, ... (+N more)]` to the one-line input: the primary first, at most eight paths (a node with no path as `id <n>`), and never more than `kMaxMessageBytes` in all. Nothing selected or no host is a warning toast and the input stays. `canAttach` reads only the host's `GetInspected()`, so a steady frame allocates nothing.
- **Revert turn** (`agentChat.revert`) is `JumpTo(position - 1)` of the active scene's edit history, one step, which stays in redo. `canRevert` is true only when no turn is in work, no remote program is attached, the history is bound to the active scene, no edit group is open (the control gate refuses `undo` in one, and a turn still committing is not yet one step) and the newest **applied** step's author is `AgentChatSession::kClientName`: a person's step on top, or an agent's step already undone, makes it false, so the button never takes a person's edit. A press re-checks (the view is a frame old) and says in a warning toast when it does nothing; it reads the step by reference, so a steady frame allocates nothing.
- `Initialize` registers the methods, so they exist while the window is closed.

## The panel

`config/panels/AgentChatPanel.xml` (window `Chat###AgentChat`, docked, hidden at start, command `view.agentChat`, View menu item "Agent Chat"; a game with its own `WidgetsConfig.xml` adds the `AssetPanelWidget` line) over the model. From the top: the service line (one `PanelText` per `serviceLine` value, a view has no style field to bind: Success when ready, Disabled when busy or starting, Warning otherwise), Start while no sidecar polls and Disconnect while one does, the errors of Start and, only as the fallback, the command to run by hand, the empty state or the transcript slot, the usage line (`PanelText`, Disabled, only with `hasUsage`), a **one-line** `PanelInput` (`submitCommand` sends on Enter: a multiline field makes Enter a new line), Send, Stop, Attach selection, Revert turn, Clear (each `enableWhen` its `can*` flag) and the line that says a message waits for the sidecar.

- **The slot** draws the session's strings as they are (no copy per frame; wrapped ImGui text, so a `%` or `##` of client text is only text) in a child that leaves room below it for the input and the buttons, and for the usage line while the view has one. It follows the newest line while the view was at the bottom at the last frame, and jumps to the end for a message the user has just sent; a user who scrolled up is left where they are. Tool rows are `<state icon> name state summary`, the icon and colour from the tool's state.
- **Not covered by the tests:** the look (colours, wrapping at a narrow width), the scrolling and Enter in the real input; look at them by hand in an editor build with the sidecar running.

## Tests

`tests/BECore/AgentChat*Test.cpp` (the session is played by calls to a `ControlService` of its own; `AgentChatAssetTest` draws the shipped asset over `AgentChatTestModel`, the model with the session and service of the test); `AgentChatClientNameTest` pins that a connection that says `client_hello {name: agentchat}` is that name in the Activity rows and in the "changed: agentchat" mark of a touched field (the connect toast is told before `client_hello`, so it does not name the client); the revert cases are in `AgentChatPanelModelTest`; the sidecar side: `tools/agentchat/tests`.
