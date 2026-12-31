# Control Tools Guidelines

## Overview

Python 3.10+ tools that drive an app through the control API (`src/Modules/RemoteControl/CLAUDE.md`; protocol: `src/Modules/BECore/Control/CLAUDE.md`) as separate processes: the engine has no MCP or Python dependency. Nothing here names an app but `BagiStress`; an app's tools live in its repository and import the client, `bagi_control_client.py`, from here.

- `tests/smoke.py` is the app-neutral smoke behind `be_add_app_control_tests`; an app with rules writes its own `SCRIPT` that calls `run_smoke()`.
- **A build that does not serve the API has no control smoke:** a release build of an app without `CONTROL_SERVER` (a game, `BagiDemo`) refuses `--control`, so `be_add_app_control_tests` and `be_add_app_scenario_tests` register nothing there (`be_target_serves_control`, `.claude/rules/cmake-rules.md`) and `tests/control_refused_smoke.py` is registered as `<Name>ControlRefused` instead: `--control` and `--mcp`, each alone in a temp folder, must end non-zero with the refusal line in that folder's `engine.log`. A Debug or editor build serves the API, so nothing is removed there.
- `bagi_mcp_tools.py` imports nothing.
- `AGENT_FILES` of `bagi_project.py` equals `ProjectAgentConfig.h`, which a test holds.
- The agent eval of the editor's MCP server: `eval/CLAUDE.md`.
- An app in a browser page cannot listen, so it dials `bagi_bridge.py` (`.claude/rules/control-web-link.md`).

## Running

The repository venv from `CI/setup_venv.*` (Windows `.venv\Scripts\python`). Tests: `.venv/bin/python -m pytest tools/control/tests`.

## Client names

A connection's name (`client_hello`, `.claude/rules/control-activity.md`) is what `BagiControlClient(name=...)` and `AppSession(client_name=...)` send. The MCP server is `mcp`, the art bridge `artgen`, the profiles' tool servers `agentchat` (a name kept for the Activity rows); plain scripts, `bagi_play.py` and the QA player send nothing. An engine without the method (`unknown_method`) is no error; another failure closes the connection.

## A server with no app to name

`launch` and `connect` answer `app` and `activeApp` `None` and `apps` `[]` when `list_apps` is `unknown_method` or `no_active_app` (a server that lists no app still has tools to use); any other error raises. A recording needs the name, so `record_start` refuses there, and a scenario played against it fails its header line.

## Scenario files

A session as JSON lines (UTF-8, blank lines skipped) replayed as a test; a broken file is a `ScenarioError` with file and line.

- **Header (line 1):** `{"scenario": 1, "app": "Stress", "flags": [...], "title": "..."}`. An unknown version is refused; `app` is checked against `list_apps.active`; `flags` are the start flags but `--control*` (`--headless` / `--manual-clock` map onto launch options, the rest go to the app).
- **Other lines:** one call each, `{"method", "params"?, "expect"?, "note"?}`, sent in order on one connection.
- **`expect`** (all members optional, all must hold):
  - `error`: the code the call must answer. An unexpected error fails the line (except in `lenient` mode), so does a missing one.
  - `result` (the whole answer), `equal` (top-level members), `pointers` (RFC 6901 pointer to value; a missing path is "absent", not `null`). JSON equality: `true` is not `1`.
  - `reference` (screenshot only): `{"png", "threshold"?, "maxShare"?, "region"?}`, `png` relative to the scenario and ending in `.png`; tolerance as in `tools/shots/CLAUDE.md`, "Comparing two pictures". Another size fails: nothing is scaled silently.
  - `versionStep`: `version` minus the last `version` seen earlier in the run, relative so a counter starting elsewhere breaks nothing.
  - `event`: `{"name", "equal"?, "timeout"?}`: a matching push arrives; it is consumed.
  - `logClean: true`: no Warning or above in the app's log since start.
- **A recording** writes only `error` and `versionStep` in the default `minimal` mode, so a scenario survives data changes and fails on what the API promises; `full` adds `result` (a screenshot gets `width` / `height` in `equal`, never the picture). The other members are written by hand.
- Not recorded: the session's own `list_apps` / `status`, a `SessionError` or a trailing `quit`.
- The engine's own player of a project's scenarios reads more members (`src/Modules/BECore/Scenario/CLAUDE.md`), which `bagi_play.py` refuses; a rule both judge has a case in `tests/data/scenario_expect_cases.json`.
- A node id of a scene call or answer belongs to one run, so a scenario names nodes by path and pins no `id` of a scene answer (`full` mode writes it into `result`: cut it).

### Playing a scenario

`bagi_play.py` stops at the first failing line. Exit codes: 0 passed; 1 failed (also an app that did not start, was lost or exited non-zero); 2 a bad file or argument (judged first, so a broken scenario fails where the app is not built); 77 no executable (ctest: skipped).

- **`logClean` is judged after `quit`**: redirected stdout is block-buffered, so a Warning may not be in the file at its line. Put it on the last line.
- **`--update`** writes the file only after a complete run; `event` is not waited for. It also writes missing or changed reference PNGs, and a reference it cannot write fails the run.
- **Reference pictures:** `references/` next to the scenario, committed, small (a fixed `maxSize`, manual clock, after a `step`). A change on purpose is `--update`, reviewed like code.

`be_add_app_scenario_tests` (`.claude/rules/cmake-rules.md`) makes every `*.jsonl` of a folder a ctest entry.

### Shrinking

`bagi_play.py <exe> <scenario> --shrink OUT` cuts a failing scenario to the calls the failure needs. Each probe plays a candidate list with every `expect` stripped but the failing line's, in `lenient` mode, since dropped calls move the versions and answers of later ones; the target line is strict (`strict_step`), because an error there is another failure.

## Comparing backends

`bagi_backends.py` plays a scenario on each profile of `PROFILES`; `browser` is never started, and a machine without the display or driver says "not available". Flags and exit codes are in its docstring.

## Equivalence of two versions

`bagi_equivalence.py` holds a port (a script rewritten in C++) to the original. Sides, setups and exit codes are in its docstring.

- A setup's header flags are not used, so one the side lacks is refused.
- **Compared:** the result, or the error code; numbers within `--tolerance` (a bool is none); `png_base64` as pictures, exactly. The integer `id` members of `scene_*` answers are dropped (they belong to one run).
- **Against a vacuous pass:** a scenario of `step`, `ping` and `quit` alone is bad input, and a run in which every other call was refused on both sides fails.

## The smoke test and the free port

`free_port()` binds port 0 and releases it, so another process may take the number first. `play_with_retry` replays once on a new port when the log holds `cannot listen on 127.0.0.1:` (`PortTaken`); other failures and a hand-given `--port` are not retried. The other starts share `launch_app` (`app_process.py`), which `AppSession.launch` and the package smokes use and which starts once more for the same line, of the control or the MCP port: nothing that wraps it retries again. In ctest the `bagi_control_smoke` lock keeps two smoke tests apart. A smoke whose executable does not exist exits 77, which ctest reads as skipped; the frame benchmarks of `tools/perf` follow the same convention.

## An app that does not exit

`AppProcess.stop` with a limit above 0 reads the threads of an app that overran it, then kills it; `exit_report` tells that kill from an exit code of the app's own (on Windows a kill leaves code 1) and carries the stacks. `bagi_play` and `bagi_equivalence` report a kill with it. The default limits of start-up and shutdown only end a hung app, so load alone does not reach them. The walker is `process_stacks.py`, also run by hand on a pid. It is a process of its own, so that walking a broken app cannot take the caller with it. A Vulkan app on a loaded Windows machine may be slow to exit through no fault of its own, with its main thread in `vkDestroyInstance` or already ending with no stacks left to read: look first for the implicit layer of another program (OBS's capture hook; `DISABLE_VULKAN_OBS_CAPTURE=1` keeps it out).

## The MCP server

`bagi_mcp.py` (setup: its docstring); no `.mcp.json` (the interpreter path is per machine). `project_new` writes a project folder (no control method creates a content file) and `launch_app(project=<dir>)` opens it; only this server has both. An app `AppSession` launches keeps to the test values of `bagi.store` (`BECore/Save/CLAUDE.md`, "The script store"), and an editor it opens in a real window gets an editor folder of the session (`BAGI_EDITOR_DIR`), not the person's. A tool that starts an editor gives it a folder with `bagi_session.editor_directory`. Contracts of the methods: the `.claude/rules/control-*-api.md` and `ui-control-api.md` files, `src/Modules/LuauHost/CLAUDE.md` ("Control methods") for `script_*`, `Reflection/CLAUDE.md` ("Reflection methods") for `get_property` .. `schema`.

- **Content editing:** one tool per control method, named as the method with its param names, adding no behaviour: a member left out is not sent (`given`), but `parent` of `scene_move_node` and `node` of `scene_put` are always sent (`null` is the scene root), and `edit_rollback` sends `force` only when true. `doc_list` sends `scope=app` unless given (the C++ server: `DEFAULTS` of `export_mcp.py`).
- **Wrap every tool in `reports_errors`.** A code of `HINTS` in `bagi_hints.py` adds a second line that says what to do; the profiles' tools and the guide topic `errors` use the same table (the editor's own server `hints_for(True)`), so a sentence says where a tool exists when not every server has it. A new code gets one there.
- The app's stdout goes to a log file: the server's stdout is the protocol.
- `AppSession.call` drops the connection on a timeout, or the late answer would be taken for the next call's.

### The guide

A model that connects to a server has no file of this repository: the instructions, `guide(topic="start")` and the tool descriptions are all it knows. **A change of a tool, a UI or bindings grammar or a content rule updates its topic.** `guide/<topic>.md` is a topic, `guide/<topic>.<profile>.md` its ending for one profile: `local` (this server, which starts apps), `editor` (the remote gateway: content only), `app` (content and scripts, after the `editor` ending) or `native` (the editor's own server, which also runs commands, sets panel fields and plays). The native server reads only the first of `native`, `app`, `editor` a topic has.

- `guide/scripts.md` is how a script runs. `script_guide` does not repeat it: with no type it answers the program's index behind one line that sends to the topic (`INDEX_HEAD` of `bagi_scripts.py`, the table's `scriptGuide`).
- A `## ` section is a recipe; its slug is the lower-cased heading (`## Node paths` is `node-paths`). A native recipe has bounds on its keywords and its size, and a native topic has a recipe: `recipe_faults` of `bagi_guide.py`, run by `tests/test_recipes.py` and by ctest `BagiMcpExport` (through `export_mcp.py`, also without `mcp`).
- A call written as `name(...)` has to be a tool of every server that serves the text, and no text names a repository document (`tests/test_guide.py`).
- `BagiPlayerControlSmoke` runs the `python` block of `guide/project.md` call by call: a tool there is named as its control method.
- **The data-only check** (`tools/player/tests/data_only_smoke.py`) makes a project, fills it and plays it through the editor's MCP tools alone (art from a stand-in server of "My GPU machine", sent projects from a stand-in `bagi-ci`), so that a project of data and scripts can still use what the engine does. It follows the recipes its `FOLLOWED` lists, each from the text the editor serves (the calls in backticks, the fenced blocks; `<name>` and `...` filled by the check): in such a recipe write every step as a call that runs as it stands. `BagiPlayerDataOnly` (the built `BagiPlayer`) is in every run; `BagiPlayerDataOnlySealed` (the flat package of the editor on a friend's environment) is `extended`, since it makes the package first.

### The tool profiles

`bagi_mcp_profiles.build_server` makes an MCP server of a `Profile`. A tool is served by being listed in `bagi_mcp_tools.py`, never by a prompt. The content tools are `bagi_mcp.py`'s, called as they are, but for those `Profile.replaces` names, which the profile defines itself.

**`REMOTE`** (`tools/agentremote/`): `REMOTE_TOOLS`, no script tool (a network client writes no code), no `host:port` in its errors.

#### The editor's own MCP server

It is the `APP` profile and runs no Python: the C++ server serves `assets/mcp/editor.json`, which `export_mcp.py` writes. The file is committed and never edited by hand.

- Run the script after any change of what is served: ctest `BagiMcpExport` fails on a stale file, and `export_mcp.py` refuses (exit 3) a text that names a tool of the local server that this one lacks.
- Its tools are `APP_TOOLS`: the gateway's less `NATIVE_OMITTED_TOOLS`, the script tools, the scenario, command, job and run tools.
- A tool's text is its row of `bagi_native_texts.py`, not its docstring: one short description and notes for the arguments that need them. Its prose is a section of the guide topic `tools`. A `Text` may carry `next` (the call that likely follows) and `next_when`, which the C++ server adds to a successful object answer, never to `tools/list`.
- The server runs a tool by its row (`run`, `renames`, `writes`, `endsGroup`; `play`, `stop`, `state_load`, `scenario_run`, `editor_command`, `editor_changes`, `editor_change_settle` and `project_restore` end the open group): a tool that does more needs a new kind of `run` there and in C++. A test holds `SCENE_WRITE_TOOLS` to `kWriteMethods` of `SceneControlGroup.cpp`.
- `prompts` and `recipes` are in the file too: `bagi_native_prompts.py` is the source of an intro and the `(topic, recipe)` it reads, which the C++ server joins from `recipes` (a missing recipe is exit 3).
- `howto(query)` searches the recipes (that part needs no editor) and, in C++, also the commands and types the words match (`McpHowtoLive`): a word of 3 or more bytes scores its best of 3 (title), 2 (keyword), 1 (text), the sum ranks, 5 hits and `total`. The rule is written twice, `bagi_guide.howto` and `AnswerHowto` of `McpProtocol.cpp`, and `GOLDEN_QUERIES` of `test_recipes.py` hold both to one answer.
- **The budget:** `McpBudgetTest` measures the bytes of `tools/list` and of `instructions` of the committed table, which every agent reads every turn. **A new tool pays for itself by a cut elsewhere in `tools/list`** (prose to `guide/tools.md`, shorter rows) before a budget is raised, and a raise states its reason in its commit.
- The context has no tool of its own: the selection is `editor_selection`, the Viewport `viewport_screenshot`, recent errors `log_since(0, "error")`, the state `editor_state`, `editor_panels()` and `status`.

#### An app's own guide

An app's author writes `<APP_ROOT>/mcp/guide/<topic>.md` and `export_app_guide.py --root <APP_ROOT>` writes the committed `assets/mcp/app.json`, which the server reads beside the engine's table (`src/Modules/BECore/Mcp/CLAUDE.md`); ctest `<Name>McpGuideCheck` fails on a stale or orphaned file. The exporter takes the recipe parser and bounds of `bagi_guide`, and needs the standard library only, since an app's checkout may have no `mcp`. It refuses what the server would reject whole, so an author learns it at the desk: its own bounds are written again in `McpAppGuide.h`, **change both**.

## Tests without the real things

`tests/fake_control_server.py` answers from a Python function; `fake_game.py` serves it as an app executable.
