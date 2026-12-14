# tools/player/e2e

The end-to-end check of "a person without C++ makes a small game with their own agent in the macOS app". It has two sides, and only one of them is ours:

- **The person** is `nocpp.py`: it drives the packaged editor over the control API as hands and eyes would: a new game from a template, the Chat panel, Play, a press of a button, a picture, Save.
- **The maker** is the person's agent: the program the Chat panel starts (`src/Widgets/AgentChat/CLAUDE.md`, "The runner"). The check writes `agent.json` (the model, the budget of a turn) and composes no agent command line.

**Why through the Chat panel**, not a `claude` of our own: it is what a person without C++ does, the maker is restricted by the editor's own code (the editor's MCP tools, no file access), so the check measures what the person gets, and a scripted program can stand in through `command` of `agent.json` with no model and no account.

```bash
P=".venv/bin/python tools/player/e2e/nocpp.py"            # bash; --out: a new folder outside every git work tree
$P start --out DIR --exe build/macos-debug/bin/BagiPlayer # or --app dist/.../BagiEngine.app (a copy is run)
$P say --out DIR "make me a snake game"                   # start, say, ... are separate runs of the script
$P play --out DIR; $P click --out DIR Restart; $P shot --out DIR playing
$P stop --out DIR; $P save --out DIR; $P judge --out DIR; $P finish --out DIR
$P run --maker reference --exe build/macos-debug/bin/BagiPlayer   # the whole path with no model; --out keeps DIR
.venv/bin/python -m pytest tools/player/e2e/tests          # no engine build
```

ctest `BagiEditorNoCppSmoke` (macOS, label `extended`) is that `run`: it needs a window session and `slangc`, as the app's smoke does.

`CHARTER.md` is the other way to run it: a real model as the maker and an agent as the person, a `/qa` charter for a release of the app.

`--agent-command .venv/bin/python tools/agentchat/tests/fake_claude.py` is the scripted maker (the `FAKE_CLAUDE_*` variables of `start` reach it); without it the app finds the person's own `claude`, and a `say` spends their account.

- **One app, many commands.** `start` leaves the app running, `DIR/session.json` names it, and `finish` stops that process and no other. An app nobody calls quits by itself after hours (`--idle-exit`).
- **The app's surroundings** are a friend's (`tools/player/tests/app_smoke.py`: no developer tools, per-user folders in `DIR`), with the `PATH` a double click gives and the person's `HOME` and `CLAUDE_CONFIG_DIR`, so their login works.
- **The ledger:** every command adds to `DIR/steps.json`; `finish` writes `report.md`, which names the first step that broke. `transcript.md`, `shots/` and `app.log` lie beside it. `DIR/editor/mcp-token` is a secret, one more reason `DIR` is never in a repository.
- **A press is `ui_click`,** so what a person presses must be an element of a canvas: `play` and `click` list the ones on screen.
- **`judge` reads only what was saved,** with programs that saw nothing of the session: the project holds content and Luau scripts, `content_validate` has no error, and the game, played with nobody touching it, logs no warning, moves and has something to press. Whether it is a good game is for whoever looks.

## The reference snake

`reference_snake.json` is the calls the scripted maker plays (`FAKE_CLAUDE_STEPS`) and `reference_snake.luau` the script its `script_write` gets. Both were written from what the editor's MCP server says (`guide`, `script_guide`, the types), so a change that breaks them breaks what a maker was told. `run` sets `FAKE_CLAUDE_STRICT`: the panel keeps only some tool rows, so a refused call has to end the turn to be seen.
