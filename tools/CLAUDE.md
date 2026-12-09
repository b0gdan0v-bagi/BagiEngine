# tools

Each tool has its own `CLAUDE.md`; Python tools have pytest suites outside ctest (`.venv/bin/python -m pytest tools/<t>/tests`).

| Folder | What |
|--------|------|
| `todo` | CLI loader of the todo store (the BagiTodo service); nothing of the store is in git |
| `control` | control API client, smoke test, scenario player, MCP server |
| `rooms` | BagiRoomServer smoke test, BagiRoomClientProbe, `load.py` (traced load run), `docker_check.py`, `Dockerfile` |
| `perf` | benchmarks, trace summary (skills `perf`, `perf-investigate`) |
| `arena` | the game-neutral runner of a bot arena; the game's adapter is named in its `.claude/rules/arena-project.md` |
| `qa` | the QA player and monkey (skills `qa`, `qa-loop`) |
| `stress` | `BagiStress`, the stress app: benchmarks and a control smoke |
| `demo` | `BagiDemo`, the demo scene of the engine's components, to look at and edit |
| `shots` | before / after pictures of scenes, PNG diff |
| `docs` | the check of the guide for people (`docs/guide/`, ctest `BagiGuideCheck`) and the tool that takes its pictures |
| `sync` | `pc_sync.py`, the git side of the skill `sync` (per-PC branches) |
| `alltests` | the full test run on demand (skill `alltests`, the deploy gate); a failure files `alltests-<test>` |
| `changelog` | engine version and changelog fragments |
| `migrate` | rewrites a game's content files to the engine's format |
| `schema` | XSDs from reflection |
| `tables` | CSV sheets (a Google Sheet by its link) of balance data to generated, checked XML configs of reflected types (`tables.py fetch` / `import` / `export` / `check`) |
| `codemod` | moves `eastl::` / `std::` names to the `BECore` aliases; `log`: `LOG_X(Format(...))` to `LOG_X("...", args)` |
| `dev` | `dev.py`: a game's products from its `dev.json` |
| `artgen` | AI art and sounds: ComfyUI, presets (skill `artgen`) |
| `ccache` | shared cache hits |
| `sweep` | `build_sweep.py`: old and stale `build/<preset>` folders of the checkouts, workers and games: dry run, then `--apply` |
| `export` | a package of a game that runs by itself, desktop or web |
| `web` | the browser build |
| `webedit` | the edits package of a browser editor and the tool that applies it to a game's checkout |
| `mobile` | `android_apk.py`: the APK of a game from an `android-*` build, and a run on a device or the emulator |
| `fuzz` | `run_fuzzers.py`, the long libFuzzer runs (`tests/Fuzz/CLAUDE.md`) |
| `natvis` | debugger views of EASTL |
| `vscode` | the `bagi-dev` panel (the Todo Workers panel comes from the BagiTodo service: `todo/CLAUDE.md`) |

## pipelines.toml

The root's `pipelines.toml` is what the owner's CI builds of this repository (`demo`, `desktop`, `windows-tests`): jobs, what they need, the gate where the owner says yes, the files they hand on. The CI reads it from the commit it builds, so a branch can change its own pipeline. It is a service of the owner's outside this repository, so the file names no address and no secret: the scripts read the `.env` of the main checkout. A step is one command without a shell, the same on macOS and Windows.

A job's worktree is cleaned before each run and has no `.venv`: `alltests.py` takes `--main-checkout`, and `--show-output` so that the CI's page has its log and reads the percent from the lines of ninja and ctest, the build targets link the venv themselves and take `--no-tests`, since the tests are a job; the web build of `demo` also takes `--smoke`, the browser smoke under the machine's Playwright venv (`tools/web/DEPLOY.md`).
