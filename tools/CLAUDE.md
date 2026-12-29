# tools

Most tools have their own `CLAUDE.md`; Python tools have pytest suites outside ctest (`.venv/bin/python -m pytest tools/<t>/tests`), except the unittest suites that `tests/CMakeLists.txt` registers, which ctest runs. No test or smoke of a tool passes or fails by how long something took: `.claude/rules/tests-module.md`, "Rules".

| Folder | What |
|--------|------|
| `common` | code the tools share, `bagi_*.py`: how a file is replaced, how a process tree is started and killed (`common/CLAUDE.md`) |
| `todo` | CLI loader of the todo store (the BagiTodo service); nothing of the store is in git |
| `newapp` | `new_app.py`: a new app in a repository of its own from a template (`newapp/CLAUDE.md`, `NEW_APP.md`) |
| `control` | control API client, smoke test, scenario player, MCP server, the tool profiles of the editor's own server and the gateway, agent eval of the editor's MCP (`control/eval/`) |
| `rooms` | BagiRoomServer smoke test, BagiRoomClientProbe, `load.py` (traced load run), `docker_check.py`, `Dockerfile` |
| `perf` | benchmarks, trace summary (skills `perf`, `perf-investigate`) |
| `arena` | the game-neutral runner of a bot arena; the game's adapter is named in its `.claude/rules/arena-project.md` |
| `qa` | the QA player and monkey (skills `qa`, `qa-loop`) |
| `stress` | `BagiStress`, the stress app: benchmarks and a control smoke |
| `demo` | `BagiDemo`, the demo scene of the engine's components, to look at and edit |
| `player` | `BagiPlayer`, the generic app that runs a project folder of data (`--project=<dir>`) |
| `shots` | before / after pictures of scenes, PNG diff |
| `docs` | the check of the guide for people (`docs/guide/`, ctest `BagiGuideCheck`) and the tool that takes its pictures |
| `sync` | `pc_sync.py`, the git side of the skill `sync` (per-PC branches) |
| `alltests` | the full test run on demand (skill `alltests`, the deploy gate); a failure files `alltests-<test>` |
| `changelog` | engine version and changelog fragments |
| `telemetry` | reads what the apps' `Telemetry` sent to their receiver (`telemetry/CLAUDE.md`) |
| `migrate` | rewrites an app's content files to the engine's format: `migrate.py` builds and runs `BagiMigrate` |
| `schema` | XSDs of the config files and script stubs (LuaLS) from reflection |
| `textures` | `BagiTextureCook`, the C++ program that cooks the pictures of content roots into KTX2 files (`src/Modules/TextureCook/CLAUDE.md`) |
| `skeleton` | offline converters into `*.skeleton.xml` (the Spine JSON export and glTF `.glb`) and the script of the sample skeleton (`skeleton/CLAUDE.md`) |
| `tables` | CSV sheets (a Google Sheet by its link) of balance data to generated, checked XML configs of reflected types (`tables.py fetch` / `import` / `export` / `check`) |
| `codemod` | moves `eastl::` / `std::` names to the `BECore` aliases; `log`: `LOG_X(Format(...))` to `LOG_X("...", args)` |
| `dev` | `dev.py`: an app's products from its `dev.json` |
| `artgen` | AI art, sounds and 3D models: ComfyUI, presets (skill `artgen`) |
| `agentremote` | the same narrowed tools for any MCP client over Streamable HTTP, behind a bearer token per user, to a control endpoint or the user's linked editor page; served on this machine or mounted by a host (`agentremote/CLAUDE.md`) |
| `ccache` | shared cache hits |
| `runlog` | `runlog.py build\|test`: a build or ctest as usual, recorded in the todo store (slow targets, cache misses, flaky tests) |
| `sweep` | `build_sweep.py`: old and stale `build/<preset>` folders of the checkouts, workers and apps: dry run, then `--apply` |
| `export` | a package of an app that runs by itself, desktop, web or Android; an app's or a project folder's macOS app or Windows folder (`--app --play`); the publish of the macOS app's zip (`app_target.py`); a project folder's web page (`--platform web`) and APK (`--platform android`, also with no SDK or JDK out of the ready player `android-player` makes); the macOS app or Windows folder of the editor (`--app`; `--chat` opens the macOS one in the Chat workspace, `--zip-name` fixes the zip's name; with a web or Android player its Export button makes a project's page or APK) |
| `web` | the browser build |
| `webedit` | the edits package of a browser editor and the tool that applies it to an app's checkout |
| `mobile` | `android_apk.py`: the APK of an app from an `android-*` build, and a run on a device or the emulator |
| `fuzz` | `run_fuzzers.py`, the long libFuzzer runs (`tests/Fuzz/CLAUDE.md`) |
| `natvis` | debugger views of EASTL |
| `vscode` | the `bagi-dev` panel (the Todo Workers panel comes from BagiApp: `todo/CLAUDE.md`) |

## GitHub workflows

`.github/workflows/` builds the engine on a clean machine, started by hand only (`workflow_dispatch`): a run on each push holds the hosted runners of the owner's account for hours. The main CI is the owner's, `pipelines.toml` below. The repository is public, so a workflow runs on GitHub-hosted runners only, uses only `actions/*`, reads no secret and publishes, signs or deploys nothing. One file per OS (`macos.yml`, `windows.yml`), so that each is started alone.

`CI/scripts/setup_vulkan_sdk.py` gives a macOS or Windows runner the Vulkan SDK (`glslc`, `slangc`, `spirv-cross`; on Windows also the `vulkan-1.dll` a runner without a GPU driver lacks): the version and the SHA-256s are pinned in it, and its install stays inside one folder, without `sudo` or a registry write. Tests: `.venv/bin/python -m pytest CI/scripts/tests/test_setup_vulkan_sdk.py`.

After the build both workflows run the default ctest preset, then the pytest suites `tools/control/tests` and `tools/todo/tests`, then the check of the number of tests; a failed ctest run leaves the other two running. Last, `newapp/tests/build_app_test.py` builds an app from the template of `newapp` (a second build of the engine), so the ccache is saved after it. ctest writes its JUnit file with whole outputs outside the checkout, and the count check reads it (`--junit`) to print the skipped cases by reason.

`CI/scripts/check_test_count.py --preset <p>` guards against a silent drop in the number of tests, against the floors of the preset in `CI/test_count_floor.json`: the ctest entries of the test preset, the gtest cases of its executables (the entries are mostly shards, whose number stays when cases or whole source files go) and the pytest cases collected in the two suites. A `null` floor is a count not taken yet: set it from the first run on that platform. A floor is lowered only in the commit that removes the tests. With `--junit` it also names skips over `CI/expected_skips.json`, which never changes its exit code. Tests: `.venv/bin/python -m pytest CI/scripts/tests/test_check_test_count.py`.

## pipelines.toml

The root's `pipelines.toml` is what the owner's CI builds of this repository (`demo`, `macos`, `editor`, `desktop`, `editor-windows`, `windows-tests`, `artgen`): jobs, what they need, the gate where the owner says yes, the files they hand on. The CI reads it from the commit it builds, so a branch can change its own pipeline. It is a service of the owner's outside this repository, so the file names no address of it and no secret: the scripts read the `.env` of the main checkout. A step is one command without a shell, the same on macOS and Windows.

After ctest, `windows-tests` runs `CI/scripts/run_python_suites.py`: the pytest suites of `artgen`, `common`, `export`, `mobile` and `CI/scripts`, which nothing else runs on Windows. A red ctest skips the step.

A job's worktree is cleaned before each run (`git clean -ffdx`) and has no `.venv` unless the job keeps it: `alltests.py` takes `--main-checkout`, and `--show-output` so that the CI's page has its log and reads the percent from the lines of ninja and ctest, the build targets link the venv themselves and take `--no-tests`, since the tests are a job; the web build of `demo` also takes `--smoke`, the browser smoke under the machine's Playwright venv (`tools/web/DEPLOY.md`).

**`keep`:** a job that builds names the repo-root folders the runner leaves in the worktree between runs (`keep = ["build/"]`; the `macos`, `editor`, `desktop`, `editor-windows` and `windows-tests` jobs also `".venv/"`), so the next run configures an existing `build/<preset>` and compiles only what changed. The runner spares the folders of every job of the file, and removes a job's `artifacts` paths before its steps: a build script must work on a folder from an earlier commit (cmake reconfigures it; `web_target.py`, `apk_target.py` and `export.py` clear or overwrite their own outputs) and never take a file of the last run for this one's. `demo.tests` keeps its own cache (`~/.cache/bagi-alltests`) and has no `keep`. The key is unknown to an older `bagi-ci`, which refuses the whole file: the runners are updated first. `bagi-ci run <pipeline> --clean` wipes the kept folders.
