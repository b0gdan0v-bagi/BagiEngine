# Agent Chat Sidecar

## Overview

The program behind the editor's Chat panel: a Python **sidecar**, a client of the control API named `agentchat` (`tools/control/CLAUDE.md`, "Client names"), that pulls the user's messages and answers them on a **backend**. The editor holds and shows the conversation and knows no model; the contract (methods, params, stale reports, limits) is in `src/Widgets/AgentChat/CLAUDE.md`, "The contract". Python 3.10+, standard library only (the tool server below needs `mcp`, as `tools/control/bagi_mcp.py`). The scripted `fake` backend needs no login; the real ones (`claude_code`, `agent_sdk`) sit behind the same `Backend`.

| File | Purpose |
|------|---------|
| `agentchat_bridge.py` | `Bridge` (one editor connection: `tick()` polls, hands a request to the backend on a worker thread, forwards its reports), `serve` (connect, wait for the editor, reconnect), `main` |
| `agentchat_backend.py` | `Backend` (`run(text, emit, cancel)`, `reset()`, `configuration_problem()`), the events a run emits (`Delta`, `ToolCall`, `Usage`), `BackendError`, `Cancelled` |
| `agentchat_backends.py` | `make_backend(name, settings, host, port, log)` (a real backend is imported only when chosen) and `tool_server_command`: the one command that starts the tool server, for both backends |
| `agentchat_fake.py` | `FakeBackend`: echoes the text back in pieces, one tool call before the last piece; the text `fail` raises `BackendError` |
| `agentchat_tools.py` | The allowlists: `CONTENT_TOOLS`, `ARTGEN_TOOLS`, `ALLOWED_TOOLS` (`mcp__bagi__<name>`), `DENIED_BUILT_INS`. Imports nothing |
| `agentchat_mcp.py` | The agent's tool server (MCP, stdio) over the editor's control API: `make_server`, `EditorLink` |
| `agentchat_artgen.py` | The art tools `generate_image`, `generate_status`, `accept_image` and their refusals over a `call(method, params)`; no `mcp` |
| `agentchat_claude_code.py` | `ClaudeCodeBackend` (the `claude` program, once per message), `build_command`, `StreamParser` (one stream-json line to events, no process) |
| `agentchat_summary.py` | The one-line texts of a tool row: `tool_label`, `summarize_input`, `summarize_result` |
| `agentchat_settings.py` | `load_settings`: `local.json` as `Settings` (the backend, the interpreter of the tool server, a block per backend) |
| `agentchat_prompt.py`, `system_prompt.md` | The agent's system prompt and its loader |
| `local.example.json`, `requirements.txt` | The settings to copy; what the tool server (`mcp`) and the `agent_sdk` backend (`claude-agent-sdk`) need |
| `headless_check.py` | The chain end to end: a headless editor, the real bridge on `--backend fake`, a message, the echoed reply with its tool row, Clear, no `step`. Exit 0 / 1, 77 (no executable, a build without the editor) |
| `tests/` | pytest over fakes: the settings, `FakeBackend`, the bridge against a fake editor that keeps the editor's side of the contract in Python (`test_agentchat_bridge.py`), the headless check when a Debug `BagiStress` is built; `conftest.py` keeps it off this machine's `local.json` |

## Running it

Start the editor with `--control`, open View > Agent Chat, then:

```bash
python3 tools/agentchat/agentchat_bridge.py [--backend fake] [--host 127.0.0.1] [--port 8765] [--exit-with-editor]
python3 -m pytest tools/agentchat/tests        # .venv/bin/python on macOS
python3 tools/agentchat/headless_check.py --exe build/macos-debug/bin/BagiStress
```

The bridge waits and reconnects while the editor is away. `--exit-with-editor` ends it with the editor (the panel will start it so). Ctrl+C or a `shutdown` from the editor cancels a run in work and exits.

## Settings

`tools/agentchat/local.json` (git-ignored; copy `local.example.json`), keys in camelCase as in `tools/artgen/local.json`:

- `backend`: `fake` (the default), `claude_code` or `agent_sdk`. `--backend` of the bridge wins over the file.
- `python`: the interpreter that runs the tool server. Empty: the checkout's `.venv` when it exists (it has `mcp`), else the sidecar's own.
- `claude_code`: `command` (the program, or a list of arguments, never split by a shell; default `claude`), `model`, `maxBudgetUsd`.
- `agent_sdk`: `apiKey`, `model`, `maxTurns`, `maxBudgetUsd`. No model name is written in code: empty is the program's default.

No file is the defaults with a log line. A file that does not parse, is not an object, names an unknown backend or key, or holds a block or a value of the wrong shape is refused (exit 2) naming the file and the key, **never the value**: the file may hold an API key, and a key never goes into an argument, a log, an error, a poll or a transcript.

## Backends

The bridge makes the backend with `make_backend` and runs each message on it; the tool server a real backend hands to the model is started by `tool_server_command`. A backend that cannot work (no program, no key, no SDK) is still made and says why from `configuration_problem()`: while no turn runs the bridge polls `state: not_configured` with that `reason` (the panel shows it), and a request that arrives anyway ends `failed` with the reason and starts no worker. The check runs on every poll, so it stays cheap. A backend's `Usage` (tokens, cost) is logged by the bridge at the turn's end; the editor has no member for it yet.

### The `claude_code` backend

Runs `claude -p --output-format stream-json` once per message on the owner's Claude subscription (`claude` logged in), the conversation kept by `--resume <session id>` from the second message, dropped by `reset`. Every restriction is on the command line (`build_command`), and a test pins each: `--mcp-config` of the one tool server with `--strict-mcp-config` (no server of the owner's joins), `--tools ""` (no built-in tool), `--allowedTools` / `--disallowedTools` of `agentchat_tools.py`, `--permission-mode dontAsk` (what is not allowed is denied, never asked: nobody answers a prompt here), `--setting-sources project` and `--disable-slash-commands` in an empty working folder of the temp dir (no `CLAUDE.md`, no `.claude/` of any repository, so the owner's hooks, plugins and servers stay out), the text last behind `--`. The child gets no `ANTHROPIC_API_KEY` / `ANTHROPIC_AUTH_TOKEN`: a stray key must not turn the subscription into API billing.

- **The stream:** text deltas become `Delta`s; a message whose text was streamed is not repeated from its `assistant` event, one that was not is taken from it. A tool call is a row `running`, then `done` / `failed` by its id, the summaries cut to one line. `result` ends the run (`is_error` or a non-success subtype is a `BackendError` with its text) and gives the session id and the `Usage`. Unknown events and block types are ignored, a line that is not JSON is only kept for the error text.
- **A missing login** is the `result` of the CLI (`is_error`, its own text), so it shows in the transcript as a failed turn; a missing program is `configuration_problem` naming the `command` setting.
- **Cancel** terminates the child, kills it after a grace, and keeps the conversation when the run had produced output; the tool server it started ends with its input, and the editor rolls back an edit group left open.
- The flags are those of `claude --help` (a test compares them when `claude` is installed) and the stream shapes are written from the documentation; the live check with a login is the owner's.

## The agent's tools

The model gets one MCP server, `agentchat_mcp.py`, and nothing else: no shell, file, git, launch, quit, record, play or ImGui tool. The names are in `agentchat_tools.py` and a test pins them, so a tool joins by an edit of that list; no prompt or permission dialog narrows the agent.

- **What is served:** the content tools of `tools/control/bagi_mcp.py` (`tools/control/CLAUDE.md`, "Content editing") and the readers `list_types`, `describe_type`, `schema`, `editor_state`, called as they are, so their schema and errors are `bagi_mcp`'s (a refusal reaches the model as `code: message`). `bagi_mcp.session` is replaced by the server's own `GameSession`.
- **Images** go through the editor's art session, as the skill `/artgen` does (`artgen_state`, `artgen_generate`, `artgen_accept`), never through `tools/artgen` directly: a run has to be the editor's current one for the Generate panel and `artgen_accept`. **What a model may spend: nothing.** `generate_image` refuses (and sends nothing) unless the service is connected and the preset is a named image preset, with no error, whose row has no `price` and whose provider has a row with no `price` and no `spend` (a provider the list lacks counts as paid); count is 1 to 4, no draft, `reference` or `maxCost` exists, and the run of a person is never cancelled (`artgen_busy` reaches the model). `accept_image` sends `seed` and `sprite` only (no `useOnSelected`, no processing settings), for an image variant of a `Done` run and a sprite name of 1 to 64 `A-Z a-z 0-9 _ -`; an existing library name needs `replace=true` (read from `library:sprites`; when it cannot be read the editor's own replace rule stands). `generate_status` with `wait_seconds` (at most 20) blocks the tool server while it polls.
- **A second control connection**, named `agentchat` (the bridge's is the first), made at the first tool call (the editor may start later) and again after a loss. An editor that is not there is a tool error naming host and port and saying to start the editor with `--control`, never a crash or a hang.
- **A group left open is rolled back by the editor.** The model's program starts the server once per run, so a run that ends or is killed closes the connection, and a connection that closes inside its edit group rolls it back (`.claude/rules/control-scene-api.md`, "Edit groups"): the safe end of a cancelled turn. The server ends when its input closes.

## Behaviour that is easy to break

- **One thread talks to the editor.** A backend runs on a worker thread and only queues its reports; `tick()` forwards them (consecutive deltas of a turn joined into one call), so the control client is never used by two threads.
- **A run is cancelled cooperatively.** `cancel` in a poll sets the run's event; a backend checks it between pieces and raises `Cancelled`. A `cancel` for a turn this process never ran (the bridge was restarted within the editor's timeout, so the editor still shows that turn running) is answered with `agentchat_done` `cancelled`, so Stop always ends a turn.
- **A refused report is dropped, not fatal.** The turn's `done` is still sent and the worker released. `unknown_method` on a poll (no panel yet, Game mode) is waited out.
- **The backend keeps the conversation**, so a reconnect to the same editor continues it; `reset` (the editor's Clear) drops it.
- **Not detected on the editor's side:** a bridge restarted within the editor's silence timeout leaves its `Running` turn running until the user presses Stop (the poll carries no turn id the sidecar runs); the cancel rule above ends it then.
