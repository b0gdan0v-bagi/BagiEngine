# Agent Chat

## Overview

The editor's chat with an agent that edits the content of the game (scene, assets) through the control API. The agent is not in the editor: a Python **sidecar** (`tools/agentchat/`, a client of the control API named `agentchat`) talks to a model and reports the conversation back. The editor holds the conversation and shows it; it knows no model. Editor only.

| File | Purpose |
|------|---------|
| `AgentChatSession.{h,cpp}` | The editor's side of the contract, no ImGui: the conversation, one turn, the sidecar's last status, the control methods. `Singleton`: it outlives the panel |
| `AgentChatAnswers.{h,cpp}` | The answers of the methods, reflected structs written by the generated `WriteJson` (an empty `Optional` is an absent key; no DOM) |

## The contract

The sidecar **pulls**, as the art service does (`ArtGen/CLAUDE.md`, "The contract"): a message sent before the sidecar connects is not lost, and the polls tell the editor the sidecar is alive. No push events (`Publish` is lost when nobody listens). Every method answers at once; a turn is never a deferred call. One turn at a time: `Queued` until a poll hands it over (`Running`), then `Done`, `Failed` or `Cancelled`.

| Method | Caller | Params | Answer |
|--------|--------|--------|--------|
| `agentchat_poll` (quiet) | sidecar, about every 0.25 s | `state` (`ready`, default / `busy` / `not_configured`), `backend`, `reason?` | `request: {turn, text}` once, `cancel: turn` while a stop is asked, `reset: true` once after Clear (before the `request` of the same answer), `shutdown: true` once (`RequestSidecarStop`; the panel has no button yet); `{}` when nothing |
| `agentchat_delta` (quiet) | sidecar | `turn, text` (appended to the assistant message) | `{stale}` |
| `agentchat_tool` (quiet) | sidecar | `turn, call` (the sidecar's id), `name`, `state` (`running` / `done` / `failed`), `summary?` | `{stale}` |
| `agentchat_done` (quiet) | sidecar | `turn, status` (`ok` / `failed` / `cancelled`), `error?` (kept with `failed`) | `{stale}` |
| `agentchat_send` | panel (the same `Send`), an agent, a test | `text` (1 to `kMaxMessageBytes` bytes) | `{turn, serviceConnected}`; `agentchat_busy`, `invalid_params` |
| `agentchat_stop` | panel, an agent, a test | none | `{}`; `agentchat_no_turn` |
| `agentchat_clear` | panel, a test | none | `{}`; `agentchat_busy` while a turn is in work |
| `agentchat_state` (quiet) | an agent, a test | none | `{service: {backend, connected, polls, reason, state}, turn: {error, id, state}, messages: [{role, text, tools: [{call, name, state, summary}]}]}` |

- **Stale.** A report whose `turn` is not the running one (an older turn, a turn that ended, a queued one) is `{"stale": true}` and changes nothing. A report with a missing `turn`, a bad `status` or tool `state` is `invalid_params`, checked before staleness.
- **Stop.** A queued turn is cancelled at once; a running one when the sidecar, after it saw `cancel` in a poll, answers `agentchat_done` `cancelled`. Clear is refused while a turn is in work and keeps turn ids counting, so a late report of a cleared turn stays stale.
- **A silent sidecar.** After `kServiceTimeoutSeconds` without a poll the sidecar is gone: `connected` is false and a `Running` turn fails with "the sidecar went away". There is no timer: every method and the panel's frame call `Refresh()`. A `Queued` turn waits for the sidecar.
- **The transcript.** The assistant message of a turn is made at its first delta or tool; a tool still `running` when the turn ends becomes `failed`. At most `kMaxMessages` messages (the oldest dropped whole), `kMaxToolsPerMessage` tools a message (more are ignored).
- **Client text** (`text`, `summary`, `name`, `call`, `reason`, `error`) is never interned and never a format string. It is cut to its named limit between UTF-8 characters, malformed bytes become U+FFFD and control characters are left out (a line break and a tab stay in message text and are a space in a one-line field); the assistant's text stops growing at `kMaxMessageBytes`. A sent text over the limit is refused, not cut.

## Lifetime and threads

The control API cannot drop a handler and the panel is re-created at every switch of the run mode, so the session registers the methods (`RegisterControl`, once per `ControlService`) and they capture it, never a widget. Before the panel exists the sidecar gets `unknown_method`. Main thread only. No method needs a frame: a conversation runs in `--editor --headless --manual-clock` with no `step`.

## Tests

`tests/BECore/AgentChat*Test.cpp` (the session is played by calls to a `ControlService` of its own); the sidecar side: `tools/agentchat/tests`.
