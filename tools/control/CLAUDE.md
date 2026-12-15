# Control Tools Guidelines

## Overview

Python 3.10+ tools that drive a game through the control API (`src/Modules/RemoteControl/CLAUDE.md`; protocol: `src/Modules/BECore/Control/CLAUDE.md`), as separate processes: the engine has no MCP or Python dependency. Nothing here names a game but `BagiStress`; a game's own tools live in its repository and import the client from here.

| File | Purpose |
|------|---------|
| `bagi_control_client.py` | Standard-library WebSocket client: `BagiControlClient.call(method, params)`, pushes in `events`, `ControlError` for an error answer; an optional `name` ("Client names") |
| `game_process.py` | `GameProcess` starts an executable with `--control`, retries until it listens, keeps its log; `build_game_command`, `free_port`, `preset_executable`, `log_problems` (Warning and above), `PORT_TAKEN_MARKER` |
| `scenario.py` | The scenario format: `load` / `dump`, `evaluate`, `minimal_expect` / `full_expect` / `updated_expect`. No other I/O |
| `bagi_session.py` | `GameSession`: one game, started (`launch`) or reached (`connect`), as plain calls; records scenarios, keeps pushes (`take_event`). No MCP code. `SessionError` is the session's refusal; the game's stays a `ControlError` |
| `scenario_shrink.py` | `shrink(items, fails, max_probes)`: delta debugging to the 1-minimal failing sublist. Pure |
| `bagi_play.py` | The scenario player: `play(exe, header, steps, update, lenient)` and the command line |
| `bagi_reference.py` | `check_reference`: the `reference` expectation of a screenshot; `default_failures_dir` |
| `bagi_backends.py` | The backend comparison (`PROFILES`, `capture_profile`) |
| `bagi_equivalence.py` | The equivalence check of two versions of a game on one scenario |
| `bagi_image.py` | `run_image_diff` (the `image_diff` tool without MCP), `ImageError`; the comparison is `tools/shots/png_diff.py` |
| `bagi_mcp.py` | The MCP server (stdio), one line per tool over `GameSession`; needs `mcp` |
| `export_mcp.py` | Writes `assets/mcp/editor.json` ("The editor's own MCP server"); needs `mcp` |
| `bagi_guide.py`, `guide/` | The topics of the `guide` tool ("The guide"); standard library only |
| `bagi_hints.py` | What to do after a refusal, by error code; standard library only |
| `bagi_native_tools.py` | The tool names of the editor's own MCP server (`APP_TOOLS`, the command and run tools, the write and group-ending lists, `DENIED_BUILT_INS`); the sidecar re-exports them; imports nothing |
| `bagi_native_mcp.py` | The editor's own MCP server: `APP`, the instructions, `EditorLink`, `build_server` and the native tools; needs `mcp`, imports nothing of `tools/agentchat/` |
| `bagi_native_prompt.py`, `native_system_prompt.md` | The chat's system prompt and its loader (`<!-- sidecar -->` parts are left out of the editor's own chat) |
| `bagi_scripts.py` | `script_guide` of this server and of the chat's: `guide/scripts.md` (it names only tools both have) before the program's `script_guide`; standard library only |
| `bagi_project.py` | `create_project`: the folder of a new data-only game (`tools/player/CLAUDE.md`), with the agent files `AGENT_FILES`, equal to `ProjectAgentConfig.h` (a test); standard library only |
| `bagi_bridge.py` | The bridge for a game in a browser page: the page dials it, and while the page is linked it offers the control endpoint; `Bridge` runs it in a thread |
| `eval/` | The agent eval of the editor's own MCP server: scenarios, a headless editor per scenario, a model agent, a baseline; no model in any test (`eval/CLAUDE.md`) |
| `tests/` | pytest and `smoke.py`, the game-neutral smoke (common methods, screenshot, UI tree, the scene by path, `set_window`) behind `be_add_game_control_tests`; a game with rules writes its own `SCRIPT` calling `run_smoke()`. `BagiStress`: `tools/stress/tests/stress_smoke.py`; the other `*_smoke.py` are `BagiStress*Smoke` ctests; `mcp_smoke.py` is `BagiEditorMcpSmoke`: the editor's own MCP server with the `mcp` package's HTTP client, with commands and Play |

**A game in a browser page** cannot listen, so it dials `bagi_bridge.py`, and the tools here connect to the bridge as to a desktop game.
The link protocol, its security rules and the command line: `.claude/rules/control-web-link.md`; its tests play the page with `tests/fake_page.py`.

## Running

The repository venv from `CI/setup_venv.*` (Windows `.venv\Scripts\python`), which installs `tools/control/requirements.txt` too (`mcp` 2.x, `pytest`, `websockets` for `tools/agentremote`). Tests: `.venv/bin/python -m pytest tools/control/tests`.

## Client names

The editor's activity journal shows who did what by the name a connection gives (`client_hello`, `.claude/rules/control-activity.md`). `BagiControlClient(name=...)` sends it in `connect()`; `GameSession(client_name=...)` passes it on. The MCP server is `mcp`, the art bridge `artgen`, the Agent Chat sidecar and its tool server `agentchat`; plain scripts, `bagi_play.py` and the QA player stay unnamed and send nothing. An engine without the method (`unknown_method`) is not an error; any other failure closes the connection.

## Scenario files

A session as JSON lines (UTF-8, blank lines skipped) replayed as a test; a broken file is a `ScenarioError` naming file and line.

- **Header (line 1):** `{"scenario": 1, "game": "Stress", "flags": [...], "title": "..."}`. An unknown format version is refused; `game` is checked against `list_games.active`; `flags` are the start flags besides `--control*` (`--headless` / `--manual-clock` map onto launch options, the rest go to the game as they are).
- **Other lines:** one call each, `{"method", "params"?, "expect"?, "note"?}`, sent in order on one connection.
- **`expect`** (all members optional, all must hold):
  - `error`: the code the call must answer. An unexpected error fails the line (except in `lenient` mode), so does a missing one.
  - `result` (the whole answer), `equal` (top-level members), `pointers` (RFC 6901 pointer to value; a missing path is "absent", not `null`). JSON equality: `true` is not `1`.
  - `reference` (screenshot only): `{"png", "threshold"?, "maxShare"?, "region"?}`, `png` relative to the scenario; tolerance as in `tools/shots/CLAUDE.md`, "Comparing two pictures". Another size fails: nothing is scaled silently.
  - `versionStep`: `version` minus the last `version` seen earlier in the run, relative so a counter starting elsewhere breaks nothing.
  - `event`: `{"name", "equal"?, "timeout"? (5)}`: a matching push arrives; it is consumed.
  - `logClean: true`: no Warning or above in the game's log since start.
- **Written by a recording:** mode `minimal` (default) only `error` and `versionStep`, so a scenario survives data changes and fails on what the API promises; `full` adds `result` (a screenshot gets `width` / `height` in `equal`, never the picture). `equal`, `pointers`, `reference`, `event`, `logClean` are written by hand. `--update` rewrites `error`, `result`, `equal`, `pointers`, `versionStep`, and keeps `reference`, `event`, `logClean`.
- **Recording** (`launch(record=)`, `connect(record=)`, `start_recording` / `stop_recording`) hooks `GameSession.call` alone: an answered or refused call is a line; not the session's own `list_games` / `status`, a `SessionError` or a trailing `quit`. `connect` records `--manual-clock` from `status`, never `--headless`. The file is written at `stop_recording`, `quit` or `close`; a recording that begins late says so (a scenario replays from a fresh start). The header, and the `game` of a launch answer (beside `activeGame`), come from `selected_game`: an editor that edits runs no game, so the one game `list_games` names is taken; with several and none active a recording is refused.
- A node id of a scene call or answer belongs to one run, so a scenario names nodes by path and pins no `id` of a scene answer (`full` mode writes it into `result`: cut it).
- Pushes are kept in a bounded deque (oldest dropped). `dump` writes a stable form, so a round trip changes nothing.

### Playing a scenario

`bagi_play.py <exe> <scenario.jsonl>` (or `--preset P --game G`) stops at the first failing line and prints `FAILED <file>:<line>  <method> <params>` (params cut at `PARAMS_SHOWN`), the expectation and the actual value; a pass prints `PASSED <file>: N calls`. Exit codes: 0 passed; 1 failed (also a game that did not start, was lost or exited non-zero); 2 a bad file or argument (judged first); 77 no executable (ctest: skipped). A taken port is retried once.

- A `step` gets the timeout of its frames.
- **`logClean` is judged after `quit`**: redirected stdout is block-buffered, so a Warning may not be in the file at its line. Put it on the last line.
- **`--update`** plays everything, rewrites the expectations and writes the file only after a complete run and prints the changed lines; `event` is not waited for; it also writes missing or changed reference PNGs (threshold 0). A reference it cannot write fails the run.
- **Reference pictures:** `references/` next to the scenario, committed, small (fixed `maxSize`, long side about 400, manual clock, after a `step`). A failure writes `<name>.actual.png` and `<name>.diff.png` into `<temp>/bagi-reference/<scenario>/` (`--failures DIR`, never inside a git work tree) and names both in the failure. A change on purpose is `--update`, reviewed like code. Example: `tools/stress/tests/scenarios/ui_reference.jsonl`.

`be_add_game_scenario_tests(<ExeTarget> DIR <folder>)` makes every `*.jsonl` of the folder a ctest entry `<ExeTarget>Scenario.<file>`; a game adds its own folder in its CMakeLists, and a new file needs no CMake edit.

### Shrinking

`bagi_play.py <exe> <scenario> --shrink OUT` cuts a failing scenario to the calls the failure needs (exit 2 if it passes). Each probe plays a candidate list with every `expect` stripped but the failing line's, in `lenient` mode (dropped calls move the versions of later ones); the target line is strict, and a probe fails when it fails with the same expectation name. `--max-probes` bounds launches (the best list so far is written at the limit); the output keeps the header and the surviving calls with their `expect`.

## Comparing backends

`bagi_backends.py <exe> <scenario> --out DIR [--backends software,window] [--threshold N] [--max-share X]` plays the calls on each profile of `PROFILES` without expectations, keeps every screenshot in `DIR/<profile>/` and diffs each with the first available profile. `software` (`--headless`) always runs; `window` uses the config's renderer in a window on the screen, `vulkan` and `sdl-gpu-api` are `--backend=<name>` in a hidden window, and a machine without the display or the driver makes any of these "not available"; `browser` is never started. Informational: exit 0 whatever differs, 1 only when `--max-share` is exceeded, 2 bad input, 77 no executable. `--out` is refused inside a git work tree.

## Equivalence of two versions

`bagi_equivalence.py <exe> <scenario> [--a-setup F] [--b-setup F] [--a-flag=X]... [--b-flag=X]... [--tolerance T] [--ignore POINTER]...` plays the scenario once per side and compares what every call answered: it is how a port (a script rewritten in C++) is held to the original. Expectations are ignored; side A is the reference.

- **A side** is the header's flags plus its own (`--content-overlay=<dir>` gives a side its own content; the tool resolves the folder, which has to exist) and its **setup**, a scenario file played first that must answer no error and is not compared (to swap a component by the scene methods). A setup's header flags are not used, so one that the side lacks is refused.
- **Compared:** the result, or the error code; numbers within `--tolerance` (a bool is none); `png_base64` as pictures, exactly. The integer `id` members of `scene_*` answers are dropped (they belong to one run); `--ignore` drops an RFC 6901 pointer of every answer.
- **Against a vacuous pass:** a scenario of `step`, `ping` and `quit` alone is bad input, and a run in which every other call was refused on both sides fails. The pass line counts the answers compared; read after each step what the port has to get right.
- Exit codes: 0 the same; 1 the first difference (file, line, pointer, both values), a failed side or a Warning or Error in a side's log; 2 bad input; 77 no executable.

## Naming the game

A game is a path or a preset and a name: `preset_executable(preset, game, root)` is `<root>/build/<preset>/bin/<game>[.exe]` (newest `bin/<Config>/` for a multi-config preset); every entry point takes exactly one of the two forms.

## The smoke test and the free port

`free_port()` binds port 0 and releases it, so another process may take the number first. `play_with_retry` replays once on a new port when the log holds `cannot listen on 127.0.0.1:` (`PortTaken`); other failures and a `--port` given by hand are not retried. In ctest the `bagi_control_smoke` lock keeps two smoke tests apart (`.claude/rules/cmake-rules.md`).

## The MCP server

`claude mcp add bagi -- .venv/bin/python tools/control/bagi_mcp.py`; no `.mcp.json` for this stdio server, the interpreter path is per machine (the root `.mcp.json` is the editor's HTTP server, `AGENT_FILES`' Claude text). The tools mirror `GameSession` and the API, one per method, under its name. `launch_game` starts `--headless --manual-clock` (screenshots work, nothing moves until `step`); `window` / `density` set its window, `editor=True` adds `--editor` (both kept in a recording's header, so a scenario replays in the editor), and a screenshot is then the whole editor window; such a game starts with its scenes edited, so the game methods are `no_active_game` until `play`; `content_overlay=<dir>` adds `--content-overlay=` and `editor_state` reads the unsaved changes (`.claude/rules/control-editor-api.md`; outside the editor a `SessionError` says to launch with `editor=True`). `project_new` writes a project folder (no control method creates a content file) and `launch_game(project=<dir>)` adds `--project=`; this server alone has both. Contracts: `.claude/rules/ui-control-api.md`, `control-scene-api.md`, `control-document-api.md`, `control-validate-api.md`, `control-qa-api.md`, `control-window-api.md`, `src/Modules/LuauHost/CLAUDE.md` ("Control methods") for the `script_*` methods, and `Reflection/CLAUDE.md`, "Reflection methods" for `get_property` .. `schema`.

- **Content editing:** one tool per control method, named as the method with the protocol's param names, and none adds behaviour: a member the model leaves out is not sent (`given`), but `parent` of `scene_move_node` and `node` of `scene_put` are always sent (`null` is the scene root; an omitted member would never mean the top level), and `edit_rollback` sends `force` only when true. The order is `launch_game(editor=True)`, read (`scene_snapshot`, `doc_open`, `doc_snapshot`), `edit_begin`, the edits, `content_validate`, `edit_commit`, then `scene_save` or `doc_save` (`scene_save`, and `doc_save` of a scene or node file, are refused while a group is open). The skill `content-edit` has the steps; the hook `.claude/hooks/bagi-content-guard.py` warns, never blocks, on a content XML written with Write, Edit or MultiEdit.

- **`image_diff(a, b, out?, threshold?, region?)`:** an operand is a PNG or `screen` (the game's picture now, `step` first). Answers stats and a preview map of at most `PREVIEW_SIZE`; `out` writes the full map outside every git work tree. An `ImageError` reaches the model like a refusal.
- **ImGui (editor only):** `GameSession.imgui_find` / `imgui_input` and the helpers `imgui_click` (by label, in a `window`: zero or several visible matches are a `SessionError` listing them; or a point), `imgui_type`, `imgui_key`, `imgui_wheel` mirror the methods of `.claude/rules/control-imgui-api.md`; MCP has `imgui_find`, `imgui_click`, `imgui_type`, `imgui_key`. They wait for the game's own frames, need no `step`, are `no_imgui` in Game mode, and a recording keeps them (a replay needs the editor).
- **Every tool is wrapped in `reports_errors`:** the server shows the model only a `ToolError`'s message, so without it `illegal_action` would read "Error executing tool X". A code of `HINTS` in `bagi_hints.py` adds a second line that says what to do; the chat's tools and the guide topic `errors` use the same table, so a sentence says where a tool exists when not every server has it. A new code gets one there.
- The game's stdout goes to a log file: the server's stdout is the protocol.
- `GameSession.call` drops the connection on a timeout, or the late answer would be taken for the next call's.

### The guide

A model that connects to a server has no file of this repository, so the server instructions, the tool `guide(topic="start")` and the tool descriptions are all it knows. **A change of a tool, a UI or bindings grammar or a content rule updates its topic.** `guide/<topic>.md` is a topic, `guide/<topic>.<profile>.md` its ending for one profile: `local` (this server, which starts games), `editor` (the remote gateway: content only), `app` (the sidecar's chat: content and scripts, after the `editor` ending) or `native` (the editor's own server, which also runs commands and plays: the topic `commands`; it reads only the first of `native`, `app`, `editor` a topic has, so `start.native.md` and `scripts.native.md` replace the endings that say it cannot play). `local` serves every topic. A topic is registered in `TOPICS` of `bagi_guide.py`. A call written as `name(...)` has to be a tool of every server that serves the text, and no text names a repository document (`tests/test_guide.py`); an example that the engine can run is a real file behind `<!-- include: path -->`. The `python` block of `guide/project.md` is run call by call by `BagiPlayerControlSmoke`, with `guide/project-bindings.xml`: a tool there is named as its control method and takes its params.

### The editor's own MCP server

The editor's MCP server is C++ and runs with no Python, so what it serves is a file: `assets/mcp/editor.json` holds the tools of `APP_TOOLS` (the gateway's, the script tools without `script_run`, and `COMMAND_TOOLS`, `EDITOR_RUN_TOOLS` (`play`, `step`, `screenshot` of the whole window...; never `quit`, `call_method`, `set_property`, `batch`, `pause`, `set_time_scale`, `record_*`; their descriptions are their own, `bagi_mcp`'s name `launch_game`) with their schemas, the `native` guide topics, the script prose, the hints, the instructions and the chat's system prompt, taken from the `APP` profile of `bagi_native_mcp.py` (names in `bagi_native_tools.py`, prompt in `native_system_prompt.md`); the sidecar and the gateway only import it, so a native tool is added there. `export_mcp.py` writes it from the Python definitions, which stay the source; it is committed and never edited by hand. Run it after a change of a served tool, a guide topic or a file one includes, a hint, the prompt or the instructions: ctest `BagiMcpExport` (`--check`) fails on a stale file. A served example path is a pattern (`config/nodes/<name>.xml`), which the content check reads. The server runs a tool by its row (`run`, `renames`, `writes`, `endsGroup`; `play`, `stop` and `editor_command` end the open group of the editor's own chat as a commit, `NATIVE_GROUP_ENDING_TOOLS`, the sidecar's `GROUP_ENDING_TOOLS` stays its own) and passes the arguments on, so a tool that does more than that needs a new kind of `run` there and in C++.

## Tests without the real things

`tests/fake_control_server.py` answers from a Python function (`push` before or after the answer); `fake_game.py` serves it as a game executable: a growing version with a `state_changed` push per action, log lines and counts, `batch`, `run_until`, a `FAKE_GAME_PICTURE` screenshot, `set_window` with the engine's limits, `imgui_find` / `imgui_input` on a fixed list of matches with `--editor`. The `fake_game_exe` fixture makes it runnable on Windows too (`FakeGame.bat`); `fake_game.py` exits after `WATCHDOG_SECONDS` without a `quit`.
