# Control Tools Guidelines

## Overview

Python 3.10+ tools that drive a game through the control API (`src/Modules/RemoteControl/CLAUDE.md`; protocol: `src/Modules/BECore/Control/CLAUDE.md`) as separate processes: the engine has no MCP or Python dependency. Nothing here names a game but `BagiStress`; a game's tools live in its repository and import the client from here.

| File | Purpose |
|------|---------|
| `bagi_control_client.py` | Standard-library WebSocket client: `BagiControlClient.call(method, params)`, pushes in `events`, `ControlError` for an error answer; an optional `name` ("Client names") |
| `game_process.py` | `GameProcess` starts an executable with `--control`, retries until it listens, keeps its log; `build_game_command`, `free_port`, `preset_executable`, `log_problems` (Warning and above), `PORT_TAKEN_MARKER` |
| `scenario.py` | The scenario format: `load` / `dump`, `evaluate`, `minimal_expect` / `full_expect` / `updated_expect`. No other I/O |
| `bagi_session.py` | `GameSession`: one game, started (`launch`) or reached (`connect`), as plain calls; records scenarios, keeps pushes (`take_event`). No MCP code. `SessionError` is the session's refusal; the game's stays a `ControlError` |
| `scenario_shrink.py` | `shrink(items, fails, max_probes)`: delta debugging to the 1-minimal failing sublist; pure |
| `bagi_play.py` | The scenario player: `play(exe, header, steps, update, lenient)` and the command line |
| `bagi_reference.py` | `check_reference`: the `reference` expectation of a screenshot; `default_failures_dir` |
| `bagi_backends.py` | The backend comparison (`PROFILES`, `capture_profile`) |
| `bagi_equivalence.py` | The equivalence check of two versions of a game on one scenario |
| `bagi_image.py` | `run_image_diff` (the `image_diff` tool without MCP), `ImageError`; the comparison is `tools/shots/png_diff.py` |
| `bagi_mcp.py` | The MCP server (stdio), one line per tool over `GameSession`; needs `mcp` |
| `export_mcp.py` | Writes `assets/mcp/editor.json` ("The editor's own MCP server"); needs `mcp` |
| `bagi_guide.py`, `guide/` | The topics of the `guide` tool ("The guide"); standard library only |
| `bagi_hints.py` | What to do after a refusal, by error code; standard library only |
| `bagi_native_tools.py` | The tool names of the editor's own MCP server (`APP_TOOLS`, the write and group-ending lists, `DENIED_BUILT_INS`); the sidecar re-exports them; imports nothing |
| `bagi_native_mcp.py` | The editor's own MCP server: `APP`, the instructions, `EditorLink`, `build_server` and the native tools; needs `mcp`, imports nothing of `tools/agentchat/` |
| `bagi_native_texts.py` | The short description of each tool of `APP_TOOLS` and the notes of its arguments, read only by `export_mcp.py` (`TEXTS`, `apply`); a description is one sentence of at most 160 characters, a note 80; standard library only |
| `bagi_native_prompts.py` | The prompts of the editor's own server (`PROMPTS`, one optional argument `request`), read only by `export_mcp.py`; standard library only |
| `bagi_native_prompt.py`, `native_system_prompt.md` | The chat's system prompt and its loader (`<!-- sidecar -->` parts are left out of the editor's own chat) |
| `bagi_scripts.py` | `script_guide` of this server and of the chat's: `guide/scripts.md` (it names only tools both have) before the program's `script_guide`; standard library only |
| `bagi_project.py` | `create_project`: the folder of a new data-only game (`tools/player/CLAUDE.md`) with `AGENT_FILES`, equal to `ProjectAgentConfig.h` (a test); standard library only |
| `bagi_bridge.py` | The bridge for a game in a browser page: the page dials it, and while linked it offers the control endpoint; `Bridge` runs in a thread |
| `eval/` | The agent eval of the editor's own MCP server: scenarios, a headless editor each, a model agent, a baseline; no model in any test (`eval/CLAUDE.md`) |
| `tests/` | pytest and `smoke.py`, the game-neutral smoke (common methods, screenshot, UI tree, the scene by path, `set_window`) behind `be_add_game_control_tests`; a game with rules writes its own `SCRIPT` calling `run_smoke()`. `BagiStress`: `tools/stress/tests/stress_smoke.py`; the other `*_smoke.py` are `BagiStress*Smoke` ctests; `mcp_smoke.py` is `BagiEditorMcpSmoke` (the editor's own MCP server over HTTP, with commands and Play) |

**A game in a browser page** cannot listen, so it dials `bagi_bridge.py`, and the tools here connect to the bridge as to a desktop game (link protocol, security and command line: `.claude/rules/control-web-link.md`; tests play the page with `tests/fake_page.py`).

## Running

The repository venv from `CI/setup_venv.*` (Windows `.venv\Scripts\python`), which installs `tools/control/requirements.txt` too (`mcp` 2.x, `pytest`, `websockets` for `tools/agentremote`). Tests: `.venv/bin/python -m pytest tools/control/tests`.

## Client names

The editor's activity journal shows who did what by a connection's name (`client_hello`, `.claude/rules/control-activity.md`). `BagiControlClient(name=...)` sends it in `connect()` and `GameSession(client_name=...)` passes it on. The MCP server is `mcp`, the art bridge `artgen`, the Agent Chat sidecar and its tool server `agentchat`; plain scripts, `bagi_play.py` and the QA player send nothing. An engine without the method (`unknown_method`) is no error; another failure closes the connection.

## Scenario files

A session as JSON lines (UTF-8, blank lines skipped) replayed as a test; a broken file is a `ScenarioError` with file and line.

- **Header (line 1):** `{"scenario": 1, "game": "Stress", "flags": [...], "title": "..."}`. An unknown version is refused; `game` is checked against `list_games.active`; `flags` are the start flags but `--control*` (`--headless` / `--manual-clock` map onto launch options, the rest go to the game).
- **Other lines:** one call each, `{"method", "params"?, "expect"?, "note"?}`, sent in order on one connection.
- **`expect`** (all members optional, all must hold):
  - `error`: the code the call must answer. An unexpected error fails the line (except in `lenient` mode), so does a missing one.
  - `result` (the whole answer), `equal` (top-level members), `pointers` (RFC 6901 pointer to value; a missing path is "absent", not `null`). JSON equality: `true` is not `1`.
  - `reference` (screenshot only): `{"png", "threshold"?, "maxShare"?, "region"?}`, `png` relative to the scenario; tolerance as in `tools/shots/CLAUDE.md`, "Comparing two pictures". Another size fails: nothing is scaled silently.
  - `versionStep`: `version` minus the last `version` seen earlier in the run, relative so a counter starting elsewhere breaks nothing.
  - `event`: `{"name", "equal"?, "timeout"? (5)}`: a matching push arrives; it is consumed.
  - `logClean: true`: no Warning or above in the game's log since start.
- **Written by a recording:** mode `minimal` (default) only `error` and `versionStep`, so a scenario survives data changes; `full` adds `result` (a screenshot gets `width` / `height` in `equal`, never the picture). The rest is written by hand. `--update` rewrites `error`, `result`, `equal`, `pointers`, `versionStep`, and keeps `reference`, `event`, `logClean`.
- **Recording** (`launch(record=)`, `connect(record=)`, `start_recording` / `stop_recording`) hooks `GameSession.call` alone: an answered or refused call is a line, not the session's own `list_games` / `status`, a `SessionError` or a trailing `quit`. `connect` records `--manual-clock` from `status`, never `--headless`. The file is written at `stop_recording`, `quit` or `close`. The header's `game` is `selected_game` (an editor runs none: the one `list_games` names; several and none active is refused).
- A node id belongs to one run: a scenario names nodes by path and pins no `id` (`full` mode writes it into `result`: cut it).
- Pushes are kept in a bounded deque (oldest dropped). `dump` writes a stable form, so a round trip changes nothing.

### Playing a scenario

`bagi_play.py <exe> <scenario.jsonl>` (or `--preset P --game G`, one form of the two: `preset_executable`) stops at the first failing line and prints `FAILED <file>:<line>  <method> <params>` (cut at `PARAMS_SHOWN`), the expectation and the actual value; a pass prints `PASSED <file>: N calls`. Exit codes: 0 passed; 1 failed (also a game that did not start, was lost or exited non-zero); 2 a bad file or argument; 77 no executable (ctest: skipped).

- **`logClean` is judged after `quit`**: redirected stdout is block-buffered, so a Warning may not be in the file at its line. Put it on the last line.
- **`--update`** plays everything, rewrites the expectations, writes the file only after a complete run and prints the changed lines; `event` is not waited for; it also writes missing or changed reference PNGs (threshold 0).
- **Reference pictures:** `references/` next to the scenario, committed, small (fixed `maxSize`, about 400, manual clock, after a `step`). A failure writes `<name>.actual.png` and `<name>.diff.png` into `<temp>/bagi-reference/<scenario>/` (`--failures DIR`, never in a git work tree) and names both. A change on purpose is `--update`.

`be_add_game_scenario_tests(<ExeTarget> DIR <folder>)` makes every `*.jsonl` of the folder a ctest entry `<ExeTarget>Scenario.<file>`; a game adds its own folder in its CMakeLists, and a new file needs no CMake edit.

### Shrinking

`bagi_play.py <exe> <scenario> --shrink OUT` cuts a failing scenario to the calls it needs (exit 2 if it passes). Each probe plays a candidate list in `lenient` mode (dropped calls move later versions) with every `expect` stripped but the failing line's; a probe fails when it fails with the same expectation name. `--max-probes` bounds launches.

## Comparing backends

`bagi_backends.py <exe> <scenario> --out DIR [--backends software,window] [--threshold N] [--max-share X]` plays the calls on each profile of `PROFILES` without expectations, keeps every screenshot in `DIR/<profile>/` and diffs each with the first available profile. `software` (`--headless`) always runs; `window` uses the config's renderer on screen, `vulkan` and `sdl-gpu-api` are `--backend=<name>` in a hidden window. Informational: exit 0 whatever differs, 1 only over `--max-share`, 2 bad input, 77 no executable.

## Equivalence of two versions

`bagi_equivalence.py <exe> <scenario> [--a-setup F] [--b-setup F] [--a-flag=X]... [--b-flag=X]... [--tolerance T] [--ignore POINTER]...` plays the scenario once per side and compares every answer: it holds a port (a script rewritten in C++) to the original. Expectations are ignored; side A is the reference.

- **A side** is the header's flags plus its own (`--content-overlay=<dir>` gives it its own content; the folder must exist) and its **setup**, a scenario file played first that must answer no error and is not compared (to swap a component by the scene methods). A setup's header flags are not used, so one the side lacks is refused.
- **Compared:** the result, or the error code; numbers within `--tolerance` (a bool is none); `png_base64` as pictures, exactly. The integer `id` members of `scene_*` answers are dropped (they belong to one run); `--ignore` drops an RFC 6901 pointer of every answer.
- **Against a vacuous pass:** a scenario of `step`, `ping` and `quit` alone is bad input, and so fails a run in which every other call was refused on both sides.
- Exit codes: 0 the same; 1 the first difference (file, line, pointer, both values), a failed side or a Warning or Error in a side's log; 2 bad input; 77 no executable.

## The smoke test and the free port

`free_port()` binds port 0 and releases it, so another process may take the number first. `play_with_retry` replays once on a new port when the log holds `cannot listen on 127.0.0.1:` (`PortTaken`); other failures and a hand-given `--port` are not retried. In ctest the `bagi_control_smoke` lock keeps two smoke tests apart (`.claude/rules/cmake-rules.md`).

## The MCP server

`claude mcp add bagi -- .venv/bin/python tools/control/bagi_mcp.py`; no `.mcp.json` (the interpreter path is per machine). `launch_game` starts `--headless --manual-clock`; `window` / `density` set its window, `editor=True` adds `--editor` and the game methods are `no_active_game` until `play`; `content_overlay=<dir>` adds `--content-overlay=` and `editor_state` reads the unsaved changes (`.claude/rules/control-editor-api.md`; outside the editor a `SessionError` says to use `editor=True`). `project_new` writes a project folder (no control method creates a content file) and `launch_game(project=<dir>)` adds `--project=`; only this server has both. Contracts: the `.claude/rules/control-*-api.md` and `ui-control-api.md` files, `src/Modules/LuauHost/CLAUDE.md` ("Control methods") for `script_*`, `Reflection/CLAUDE.md` ("Reflection methods") for `get_property` .. `schema`.

- **Content editing:** one tool per control method, named as the method with the protocol's param names, adding no behaviour: a member left out is not sent (`given`), but `parent` of `scene_move_node` and `node` of `scene_put` are always sent (`null` is the scene root), and `edit_rollback` sends `force` only when true. `scene_save`, and `doc_save` of a scene or node file, are refused while a group is open; the order of the steps is in the skill `content-edit` and the topic `content`.

- **`image_diff(a, b, out?, threshold?, region?)`:** an operand is a PNG or `screen` (the game's picture now, `step` first). Answers stats and a preview map of at most `PREVIEW_SIZE`; `out` writes the full map outside every git work tree; an `ImageError` is a refusal.
- **ImGui (editor only):** `GameSession.imgui_find` / `imgui_input` and `imgui_click` (by label: zero or several matches are a `SessionError`), `imgui_type`, `imgui_key`, `imgui_wheel` mirror `.claude/rules/control-imgui-api.md`; MCP has `imgui_find`, `imgui_click`, `imgui_type`, `imgui_key`. No `step` needed, `no_imgui` in Game mode, a recording keeps them.
- **Every tool is wrapped in `reports_errors`:** the model sees only a `ToolError`'s message, so without it `illegal_action` would read "Error executing tool X". A code of `HINTS` in `bagi_hints.py` adds a second line that says what to do; the chat's tools and the guide topic `errors` use the same table (the editor's own server `hints_for(True)`), so a sentence says where a tool exists when not every server has it. A new code gets one there.
- The game's stdout goes to a log file: the server's is the protocol.
- `GameSession.call` drops the connection on a timeout, or the late answer would be the next call's.

### The guide

A model that connects to a server has no file of this repository: the instructions, `guide(topic="start")` and the tool descriptions are all it knows. **A change of a tool, a UI or bindings grammar or a content rule updates its topic.** `guide/<topic>.md` is a topic, `guide/<topic>.<profile>.md` its ending for one profile: `local` (this server, which starts games), `editor` (the remote gateway: content only), `app` (the sidecar's chat: content and scripts, after the `editor` ending) or `native` (the editor's own server, which also runs commands, sets panel fields and plays: the topics `commands`, `panels`, `tools` (what each tool takes and answers), `limits` and `calls`; `animation`, `particles`, `audio` serve all; it reads only the first of `native`, `app`, `editor` a topic has, so `start.native.md` and `scripts.native.md` replace the endings that say it cannot play). `local` serves every topic. A topic is registered in `TOPICS` of `bagi_guide.py`. **A `## ` section is a recipe** (`recipes(profile)`, `read(topic, profile, recipe)`; its slug is the lower-cased heading, `## Node paths` is `node-paths`): a line `<!-- keywords: a, b -->` under its heading names the words an agent searches for and is dropped from every served text; a native recipe has 3 to 8 of them and at most 2000 bytes (`tests/test_recipes.py`), so a long topic is split. A call written as `name(...)` has to be a tool of every server that serves the text, and no text names a repository document (`tests/test_guide.py`); a runnable example is a file behind `<!-- include: path -->`. `BagiPlayerControlSmoke` runs the `python` block of `guide/project.md` call by call: a tool there is named as its control method.

### The editor's own MCP server

The editor's MCP server is C++ and runs with no Python, so what it serves is a file: `assets/mcp/editor.json` holds the tools of `APP_TOOLS` (`bagi_native_tools.py`: the gateway's less `NATIVE_OMITTED_TOOLS` (`schema`: the sidecar keeps it), the script tools without `script_run`, the command, job and run tools; never the game-driving ones: `test_the_tools_never_served_are_not_in_the_file` lists them). A tool's description is the one line of `bagi_native_texts.py`, its prose its section of the topic `tools`, the schemas are slimmed (no `title`, no `null`); a `Text` may carry `next` (at most 120 characters: the call that likely follows) and `next_when` (an answer member that must be there), which the C++ server adds to a successful object answer of the row, never to `tools/list`; the `native` guide topics, the script prose, the instructions and the chat's prompt (`native_system_prompt.md`) come from the `APP` profile of `bagi_native_mcp.py`, which the sidecar and the gateway import: add a native tool there. The hints are `hints_for(True)` of `bagi_hints.py` (the shared table with `NATIVE_HINTS` over it, for tools this server lacks). `export_mcp.py` writes it from the Python definitions, which stay the source; it is committed and never edited by hand. Run it after any change of what is served (tool, text, topic, hint, prompt, instructions): ctest `BagiMcpExport` (`--check`) fails on a stale file, and `build()` refuses (exit 3) a served text that names a tool of another server this one lacks (`SIDECAR_ONLY_TOOLS` names the sidecar's). The server runs a tool by its row (`run`, `renames`, `writes`, `endsGroup`; `play`, `stop` and `editor_command` end the open group as a commit, `NATIVE_GROUP_ENDING_TOOLS`) and passes the arguments on: a tool that does more needs a new kind of `run` there and in C++. The file also holds `prompts` (`bagi_native_prompts.py` stays the source: an intro and the `(topic, recipe)` it reads, which the C++ server joins from `recipes` when asked; a read of a missing recipe is exit 3, the texts go through `check_names`) and `recipes` (each with its `text`) and `howto(query)` (`HOWTO_TOOLS`, `run: howto`, its guide part needs no editor, as `guide`) searches them, and the C++ server also asks the editor for the commands and the types the words match (`McpHowtoLive`; the Python `howto` stays guide-only): a query word of 3 or more bytes scores its best of 3 (in the title), 2 (in a keyword), 1 (in the text), the sum over the words ranks, 5 hits and `total`; the rule is written twice, `bagi_guide.howto` and `AnswerHowto` of `McpProtocol.cpp`, and `GOLDEN_QUERIES` of `test_recipes.py` hold both to one answer.

**The budget:** `McpBudgetTest` measures `tools/list` and `instructions` of the committed table, which every agent reads at every turn; over a budget, move prose to `guide/tools.md` or shorten the row of `bagi_native_texts.py`, and raise a constant only with a reason.

**The context has no tool of its own:** the selection is `editor_selection`, the Viewport `viewport_screenshot`, recent errors `log_since(0, "error")`, the state `editor_state`, `editor_panels()` and `status`. The answer of a long row (`started`, `watch`, `job`) is C++, told by the topic `commands`; its wait is `job_status`'s `wait`.

## Tests without the real things

`tests/fake_control_server.py` answers from a Python function (`push` before or after the answer); `fake_game.py` serves it as a game executable: a growing version with a `state_changed` push per action, log lines and counts, `batch`, `run_until`, a `FAKE_GAME_PICTURE` screenshot, `set_window`, `imgui_*` on a fixed list with `--editor`. It exits after `WATCHDOG_SECONDS`.
