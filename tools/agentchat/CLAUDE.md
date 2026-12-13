# Agent Chat Sidecar

## Overview

The program behind the editor's Chat panel: a Python **sidecar**, a client of the control API named `agentchat` (`tools/control/CLAUDE.md`, "Client names"), that pulls the user's messages and answers them on a **backend**. The editor holds and shows the conversation and knows no model; the contract (methods, params, stale reports, limits) is in `src/Widgets/AgentChat/CLAUDE.md`, "The contract". Python 3.10+, standard library only (the tool server below needs `mcp`, as `tools/control/bagi_mcp.py`). Three backends sit behind one `Backend`: the scripted `fake` (no login), `claude_code` (the `claude` program, a Claude subscription) and `agent_sdk` (the Claude Agent SDK, an API key); the two real ones give the model the one tool server below and nothing else.

| File | Purpose |
|------|---------|
| `agentchat_bridge.py` | `Bridge` (one editor connection: `tick()` polls, hands a request to the backend on a worker thread, forwards its reports), `serve` (connect, wait for the editor, reconnect), `main` |
| `agentchat_backend.py` | `Backend` (`run(text, emit, cancel)`, `reset()`, `configuration_problem()`), `ConversationBackend` (the run state the two real backends share: settings, the session id, the generation that a Clear moves, the one-run guard), the events a run emits (`Delta`, `ToolCall`, `Usage`), `BackendError`, `Cancelled`, and the turn's label: `group_label(text)`, `server_command_for_turn(command, text)` |
| `agentchat_backends.py` | `make_backend(name, settings, host, port, log)` (a real backend is imported only when chosen) and `tool_server_command`: the one command that starts the tool server, for both backends |
| `agentchat_fake.py` | `FakeBackend`: echoes the text back in pieces, one tool call before the last piece; the text `fail` raises `BackendError` |
| `agentchat_tools.py` | The allowlists: `CONTENT_TOOLS`, `ARTGEN_TOOLS`, `SCRIPT_TOOLS`, `CONTEXT_TOOLS`, `ALLOWED_TOOLS` (`mcp__bagi__<name>`), `DENIED_BUILT_INS`, and the two classes the group needs: `SCENE_WRITE_TOOLS`, `GROUP_ENDING_TOOLS`. Imports nothing |
| `agentchat_mcp.py` | The agent's tool server (MCP) over the editor's control API: `build_server` of a `Profile`, `EditorLink`, the art, script and context tools |
| `agentchat_group.py` | `TurnGroup`: the turn's edit group, opened and committed by the tool server over a `call(method, params)`; no `mcp` |
| `agentchat_artgen.py` | The art tools `generate_image`, `generate_status`, `accept_image` and their refusals over a `call(method, params)`; no `mcp` |
| `agentchat_files.py` | The file tools `game_docs` and `view_variant` and their allowlist checks over a `call(method, params)`; no `mcp` |
| `agentchat_scripts.py`, `script_guide.md` | The tools `script_guide` and `script_run` over a `call(method, params)`, and the guide's hand-written prose; no `mcp` |
| `agentchat_claude_code.py` | `ClaudeCodeBackend` (the `claude` program, once per message), `build_command`, `StreamParser` (one stream-json line to events, no process) |
| `agentchat_agent_sdk.py` | `AgentSdkBackend` (the Claude Agent SDK, one `query` per message), `build_options`, `message_event` (an SDK message as the CLI's stream event) |
| `agentchat_summary.py` | The one-line texts of a tool row; a picture's data never reaches one |
| `agentchat_settings.py` | `load_settings`: `local.json` as `Settings` (the backend, the interpreter of the tool server, a block per backend) |
| `agentchat_prompt.py`, `system_prompt.md` | The agent's system prompt and its loader |
| `local.example.json`, `requirements.txt` | The settings to copy; what the tool server (`mcp`) and the `agent_sdk` backend (`claude-agent-sdk`) need |
| `headless_check.py` | The chain end to end in a headless editor: the restart rule, then a message on `--backend fake` (the echo) or `claude_code` (the real backend over `tests/fake_claude.py` and the real tool server, one step that `undo` takes back). Exit 0 / 1, 77 (no executable, no editor, no `mcp`) |
| `mechanic_check.py` | Whether a model gets a game mechanic working through the tools alone: tasks on `BagiDemo`, each in an editor of its own over a content overlay, judged by the check's control calls, never by the reply. By default the fake `claude` runs reference solutions, so the tasks and the chain are proven with no account, and the guide's Luau blocks must compile; `--live [--model NAME]` runs the real `claude`. Exit codes as `headless_check.py` |
| `tests/` | pytest over fakes (a fake editor, control server and `claude`), the two checks when a Debug `BagiStress` / `BagiDemo` is built; `conftest.py` keeps it off this machine's `local.json` |

## Running it

Open View > Agent Chat in the editor and press **Start the agent**: the panel turns the control API on when it is off and runs the bridge below for it (`--exit-with-editor --log <editor user folder>/agentchat-bridge.log`; Disconnect ends it). By hand, with the editor started with `--control`:

```bash
python3 tools/agentchat/agentchat_bridge.py [--backend fake] [--settings FILE] [--host 127.0.0.1] [--port 8765] [--exit-with-editor] [--log FILE]
python3 -m pytest tools/agentchat/tests        # .venv/bin/python on macOS
python3 tools/agentchat/headless_check.py --exe build/macos-debug/bin/BagiStress [--backend claude_code]
python3 tools/agentchat/mechanic_check.py --exe build/macos-debug/bin/BagiDemo    # --live: the owner's
```

The bridge waits and reconnects while the editor is away; Ctrl+C or a `shutdown` from the editor cancels a run in work and exits.

## Settings

`tools/agentchat/local.json` (git-ignored; copy `local.example.json`), keys in camelCase as in `tools/artgen/local.json`:

- `backend`: `fake` (the default), `claude_code` or `agent_sdk`. `--backend` of the bridge wins over the file, `--settings FILE` names another file (the checks do, so the machine's is never read).
- `python`: the interpreter that runs the tool server. Empty: the checkout's `.venv` when it exists (it has `mcp`), else the sidecar's own.
- `claude_code`: `command` (the program, or a list of arguments, never split by a shell; default `claude`), `model`, `maxBudgetUsd`.
- `agent_sdk`: `apiKey`, `model`, `maxTurns`, `maxBudgetUsd`. No model name is written in code: empty is the program's default.

No file is the defaults with a log line. A file that does not parse, is not an object, names an unknown backend or key, or holds a block or a value of the wrong shape is refused (exit 2) naming the file and the key, **never the value**: the file may hold an API key, and a key never goes into an argument, a log, an error, a poll or a transcript.

## Backends

The bridge makes the backend with `make_backend` and runs each message on it. A backend that cannot work (no program, no key, no SDK) is still made and says why from `configuration_problem()`: while no turn runs the bridge polls `state: not_configured` with that `reason` (the panel shows it), and a request that arrives anyway ends `failed` with the reason and starts no worker. A backend's `Usage` (tokens, cost) events of a run are logged and summed by the bridge into the `usage` of `agentchat_done`, which the editor keeps and shows. A subscription's `costUsd` is the program's own number, not a bill.

### The `claude_code` backend

Runs `claude -p --output-format stream-json` once per message on the owner's Claude subscription (`claude` logged in), the conversation kept by `--resume <session id>` from the second message, dropped by `reset`. Every restriction is on the command line (`build_command`): `--mcp-config` of the one tool server with `--strict-mcp-config` (no server of the owner's joins), `--tools ""` (no built-in tool), `--allowedTools` / `--disallowedTools` of `agentchat_tools.py`, `--permission-mode dontAsk` (denied, never asked: nobody answers a prompt here), `--setting-sources ""` and `--disable-slash-commands` in a working folder of the temp dir (no `CLAUDE.md`, `.claude/`, hook, plugin or server of the owner joins), the text last behind `--`. The child gets no `ANTHROPIC_API_KEY` / `ANTHROPIC_AUTH_TOKEN`: a stray key must not turn the subscription into API billing.

- **The stream:** text deltas become `Delta`s (a message whose text was streamed is not repeated from its `assistant` event). A tool call is a row `running`, then `done` / `failed` by its id. `result` ends the run (`is_error` or a non-success subtype is a `BackendError` with its text) and gives the session id and the `Usage`. A line that is not JSON is only kept for the error text.
- **A missing login** is the `result` of the CLI (`is_error`, its own text), so it shows in the transcript as a failed turn; a missing program is `configuration_problem` naming the `command` setting.
- **Cancel** terminates the child, kills it after a grace, and keeps the conversation when the run had produced output; the tool server it started commits its group as the input closes.

### The `agent_sdk` backend

Runs one `claude_agent_sdk.query` per message on an **API key, which bills the API** (not the subscription): `pip install -r tools/agentchat/requirements.txt` in the interpreter of the sidecar, and `ANTHROPIC_API_KEY` in its environment or `apiKey` in the block (the variable wins). `build_options` sets the same restrictions through the SDK's options, `resume` from the second message, `model` / `max_turns` / `max_budget_usd` only when set.

- **The key** is in `options.env` (the child's environment) and nowhere else; every text that leaves the backend (an error, a log line) has it replaced. A missing key or SDK is `configuration_problem` (the SDK is looked up with `find_spec`, imported only when a run starts).
- **The stream:** `message_event` turns each SDK message into the event shape of the CLI's stream and the same `StreamParser` reads it, so both backends show a turn alike. An exception of the SDK (no CLI, no login, the network) is a `BackendError` with its message.
- **Cancel:** the run is `asyncio.run` on the worker thread, so no loop outlives a turn; a watcher thread cancels the task when `cancel` is set.

## The agent's tools

The model gets one MCP server, `agentchat_mcp.py`, and nothing else: no shell, file, git, launch, quit, record, raw play or ImGui tool. The names are in `agentchat_tools.py`.

- **Two profiles** of the one definition: stdio (`make_server`, the rest of this section) and **remote** (`build_server(REMOTE, ...)`, `tools/agentremote/`): `REMOTE_TOOLS` alone (no art, file or script tool: a network client opens no path and writes no code), no edit group, no `host:port` in its errors, the link asked for on each call.
- **What is served:** the content tools of `tools/control/bagi_mcp.py` (`tools/control/CLAUDE.md`, "Content editing") and the readers `list_types`, `describe_type`, `schema`, `editor_state`, called as they are, so their schema and errors are `bagi_mcp`'s (a refusal reaches the model as `code: message`).
- **Context:** `editor_selection` and `viewport_screenshot` are the control methods of the same names (`.claude/rules/control-editor-api.md`) called as they are, `viewport_screenshot` as an MCP image (not `screenshot`, which is the whole editor window and stays out); `view_variant` and `game_docs` are the file tools below.
- **Scripts** are the one code the agent writes: the `script_*` content tools are `LuauHost`'s control methods (`src/Modules/LuauHost/CLAUDE.md`, "Control methods"), which hold a client to a `.luau` under `assets/`. A write is a file at once, outside the turn's step, so Undo and Revert turn leave it: the prompt asks to read first and to name the files written.
- **`script_guide`** is the prose of `script_guide.md` with lists made from the running editor's `schema`, or one type's annotation by `tools/schema/schema_to_luals.py`: the stubs of every type are too large for a model.
- **`script_run`** is the only way the agent runs a game, instead of the raw `play`, `stop`, `step` and `ui_click`: bounded, refused unless the editor is in Edit (a running game is the person's), and the Play is stopped on every path (`EditorLink.call` connects again for it). The components' errors are read before the Stop, which takes them back, and the log after it, for what a script's `stop` says. A tool server killed inside a run leaves the editor in Play: the person presses Stop.
- **Images** go through the editor's art session, as the skill `/artgen` does (`artgen_state`, `artgen_generate`, `artgen_accept`), never through `tools/artgen` directly: a run has to be the editor's current one for the Generate panel and `artgen_accept`, which is the Generate panel's own Accept (`src/Widgets/ArtGen/CLAUDE.md`); no scene group takes it back. **What a model may spend: nothing.** `generate_image` refuses (and sends nothing) unless the service is connected and the preset is a named image preset, with no error, whose row has no `price` and whose provider has a row with no `price` and no `spend` (a provider the list lacks counts as paid); no draft, `reference` or `maxCost` exists, and the run of a person is never cancelled (`artgen_busy` reaches the model). `accept_image` sends `seed` and `sprite` only, for an image variant of a `Done` run; an existing library name needs `replace=true`. `generate_status` with `wait_seconds` polls while holding the tool server's one control connection: the tools of the server run one at a time (`EditorLink.lock`), so every other call waits for it.
- **Files** (`agentchat_files.py`): a model reads only the game's markdown docs and the pictures of the editor's current art run, and never names a path to open. `game_docs(path)` serves one allowlist (`README.md`, `CLAUDE.md`, `docs/**/*.md`, `<folder>/CLAUDE.md`, also under `engine/`) from `artgen_state.gameRoot`: a name with a `.`, `..`, empty or hidden part, a `\`, a `:`, a control character, too long or off the list is refused before any file is looked at, every part is checked with `lstat` (a link anywhere is refused; the root itself may be a link), the file is opened without following a link, must be a plain file (a long one is cut and says so). With no path it lists the allowed names. `view_variant(seed, max_size)` opens only the `path` the editor reports for a variant of the current run (a plain `.png` of a bounded size), refuses a header that claims more pixels than the data holds before the reader allocates, and answers the picture shrunk to `max_size` (8-bit RGB / RGBA, not interlaced; anything else is a refusal naming it). The check is not atomic against someone who can write the game folder.
- **A second control connection**, named `agentchat` (the bridge's is the first), made at the first tool call (the editor may start later) and again after a loss. An editor that is not there is a tool error naming host and port and saying to start the editor with `--control`, never a crash or a hang.
- **The tool server owns the turn's edit group.** A group belongs to one control client and, while it is open, the editor refuses the scene writes of every other client (`.claude/rules/control-scene-api.md`, "Edit groups"), so the bridge cannot hold it for the model: the model's writes come over the tool server's connection, and that connection opens the group. `TurnGroup` calls `edit_begin` before the first tool of `SCENE_WRITE_TOOLS` and `edit_commit` when the server's input closes, which is when the model's program ends the run. A turn that writes nothing opens nothing and leaves no step. The model has no `edit_begin`, `edit_commit` or `edit_rollback`; inside a turn its way back is `undo`.
- **The label** `agent: <first line of the message>` (`group_label`: whitespace collapsed, control and invisible characters left out, cut at 100 bytes with an ellipsis, `agent turn` when nothing is left) is handed to the server as `--group-label` by `server_command_for_turn`, called per run before the CLI's `--mcp-config` or the SDK's `mcp_servers` are built. **So the first 100 bytes of the person's message are in the argument list of a process on this machine.**
- **The ending tools** (`GROUP_ENDING_TOOLS`) are `undo`, `redo`, `scene_save` and `doc_save`, refused to everyone while a group is open, and `script_run`, whose Play would end it: the server commits first. A turn that saves, undoes or runs is two steps, and the next write opens a new group. A scene write added to the editor's gate (`kWriteMethods` of `SceneControlGroup.cpp`) goes into one of the two lists.

## Behaviour that is easy to break

- **The restrictions are in code, not in the prompt**, which only asks for good manners (check the content, save on request). A new tool joins by an edit of `agentchat_tools.py` and the server.
- **A turn cut short keeps its edits as one step.** Stop or a failure ends the model's program, the server sees its input close and commits what was done; the person takes it back with Revert turn or Undo. The editor rolls back only the group of a server that was killed before it could commit (its connection closed inside the group, `.claude/rules/control-scene-api.md`, "Edit groups").
- **A group the editor dropped is opened again.** A Play commits a group and a change of scene drops it, neither telling its owner, so `before_write` asks `history {limit: 1}` before each write and opens a new group when `group` is null; a lost connection is `forget()`. `edit_open` (a person's group) or `no_scene` on `edit_begin` does not stop the write: the editor's own refusal reaches the model.
- **Unknown stream events and block types are ignored** by both backends: the formats grow, and a new kind must not fail a turn.
- **One thread talks to the editor.** A backend runs on a worker thread and only queues its reports; `tick()` forwards them (consecutive deltas of a turn joined into one call), so the control client is never used by two threads.
- **A run is cancelled cooperatively.** `cancel` in a poll sets the run's event; a backend checks it between pieces and raises `Cancelled`. A `cancel` for a turn this process never ran (the bridge was restarted within the editor's timeout, so the editor still shows that turn running) is answered with `agentchat_done` `cancelled`, so Stop always ends a turn.
- **A refused report is dropped, not fatal**; the turn's `done` is still sent. `unknown_method` on a poll (no panel yet, Game mode) is waited out.
- **The backend keeps the conversation** over a reconnect; `reset` (the editor's Clear) drops it.
- **A restart is detected by the editor:** every poll carries `turn`, the id this process runs (`0` none), by which the editor fails a predecessor's turn (`src/Widgets/AgentChat/CLAUDE.md`, "A restarted sidecar"); the cancel rule above covers an older editor, which ignores it.

## Left to the owner's live check

No test uses a model, a login or the network. What needs the owner's account: `mechanic_check.py --live`, whether a real model manages from `script_guide` alone (it names a `game_docs` call); "Add a node called X under the root and give it a red sprite" is one `agent: ...` step by `agentchat` that one Revert turn takes away; Stop in the middle leaves its edits as one step; "save the scene" in a turn is two steps; the usage line shows tokens and cost; a model that reads MCP images reads `viewport_screenshot` and `view_variant`. A person's own edit in the Scene Editor during a turn joins the agent's open group, so Revert turn takes it back too. A windowed editor is the owner's too: the headless check proves `viewport_screenshot` on the software renderer, not on Metal, `script_run` runs on the manual clock there, and the panel's Start from a desktop launch is only tested over fakes. The flags of `claude` and the names of the SDK are written from `claude --help` and the SDK's `types.py` (release 0.2.191), so a mismatch shows only in a live run: `claude_code` with a logged-in `claude`, then `agent_sdk` with its requirements and a key; a small scene change, Undo, and a request outside the rules (a shell command) that must be refused.
