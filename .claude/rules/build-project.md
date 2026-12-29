---
paths:
  - "**/CMakeLists.txt"
  - "CMakePresets.json"
  - "CMakeUserPresets.json"
  - "**/*.cmake"
  - "CI/**/*"
---

# Build, format and include facts of this repository

Read by the skills `build`, `clang-format` and `strip-pch-includes`, and for its section "Presets by purpose" by `qa` and `perf` (they read it by path: it is not loaded into every session). The first three skills are the same text in the engine repository and in an app that carries the engine as the submodule `engine/` (symlinks into `engine/.claude/skills/`); what differs between the repositories is here. An app has a file of the same name with the same headings and fields: this file is its template. The todo areas are in `todo-project.md`, not here.

## Terms

| Term | Meaning |
|------|---------|
| `<engine>` | `.` in the engine repository, `engine` in an app: the folder with `CI/`, `cmake/` and `.venv`. The same term as in `todo-loop` ("Areas and the repository rules"). |
| `<R>` | the repository to build or format. `.` by default (the repository the session runs in). `engine` only for engine work done from an app checkout; then the skills run from `engine/` and read `engine/.claude/rules/build-project.md`, so `<engine>` is `.` there. Every path below is relative to `<R>`. |
| `<product>` | the app executable of `<R>`, from the field `Product`. |
| `<tests>` | the test targets of `<R>`, from the field `Tests`. |
| `<py>` | the Python interpreter that runs `CI/scripts/*.py`, from the field `Python` (below). |
| `<p>` | the preset the skill picked. |

## Build

Fields the `build` skill reads. An app fills every row.

| Field | Meaning | Engine value |
|-------|---------|--------------|
| Product | the executable (target name; the file is `build/<preset>/bin/<name>[.exe]`) | `BagiStress` |
| Tests | the gtest targets; the argument `tests` builds exactly these (`--target <tests>`) | `BagiEngineTests BagiVulkanTests BagiSdlGpuTests StressTests DemoTests PlayerTests` |
| Default build | what `cmake --build --preset <p>` with no `--target` builds | every target: the product, `BagiDemo`, `BagiPlayer` and the test executables |
| Source paths | the paths of `git status --porcelain -- <paths>` (a configure trigger) and of the `BE_CLASS` / `BE_EVENT` / `BE_REFLECT_FIELD` search | `src tests tools/stress tools/demo tools/player` |
| Extra configure triggers | cases besides the common ones (below) that need `cmake --preset <p>` | a change of `BE_WITH_EDITOR` (`-DBE_WITH_EDITOR=...`, or a switch between a preset with and without the editor): the set of runtime and test sources changes (see "Gotchas") |
| Extra failure hints | cause and fix for a configure, compile or link failure that is specific to this repository | see "Failure hints" |
| Extra gotchas | facts about the output, the tests or the run that hold only here | see "Gotchas" |
| Test run | what `ctest --preset <p>` runs here and what it needs | see "Tests" |
| Local overrides, editor | where per-machine settings and the IDE setup are described | below, "Local overrides" and "VS Code" |

The `build` skill runs the build as `python3 <engine>/tools/runlog/runlog.py build --preset <p> ...` (same cmake commands and exit code, the run is recorded: "Recorded runs" under "Tests"); the plain `cmake --build --preset <p>` is the same build.

The common configure triggers (the skill states them; a repository adds to them with `Extra configure triggers`): no `build/<p>/CMakeCache.txt`, the argument `configure`, added, deleted, renamed or untracked files under the source paths (sources are globbed without `CONFIGURE_DEPENDS`), a change in `CMakePresets.json`, `CMakeUserPresets.json` or any `*.cmake`, and a changed or new file under the source paths that contains `BE_CLASS`, `BE_EVENT` or `BE_REFLECT_FIELD` (reflection code is generated only at configure time).

### Failure hints

Engine:

- `glslc`, `slangc` or `spirv-cross not found` (the shader cook of a desktop build needs the last two; a web or Android build takes a desktop cook instead, `tools/web/DEPLOY.md`): install the Vulkan SDK of `README.md` (it carries all three; a configure takes its folder from the `VULKAN_SDK` its installer sets) or set `VULKAN_SDK` in `CMakeUserPresets.json` (see "Local overrides").
- Windows, `No MSVC libraries found` or `No Windows 10/11 SDK found` at configure: install the Build Tools with the C++ workload (the message has the command) or name the folders (`cmake/CLAUDE.md`, "The Windows toolchain").
- `slangc <version> was found ..., <minimum> or newer is needed` (the shader cook, or a program that compiles a shader): the `slangc` of `VULKAN_SDK` or `PATH` is too old. Install the Vulkan SDK 1.4.363.0 or newer, or point `VULKAN_SDK` at one (see "Local overrides").
- A missing submodule (`external/*` not found): `git submodule update --init`. The tests need `external/googletest`: `git submodule update --init external/googletest`.
- Web, `cmake --preset` (the generate step, not `cmake --build`) reports `Impossible to link target '<App>' because the link item 'BECoreModule' ... has already occurred with the feature 'WHOLE_ARCHIVE'`: the Emscripten toolchain defines the `WHOLE_ARCHIVE` link feature without attributes; `cmake/BagiWeb.cmake` sets `CMAKE_LINK_LIBRARY_WHOLE_ARCHIVE_ATTRIBUTES` (`OVERRIDE=DEFAULT`) on the web.
- Web, `error: Unknown platform` / `Unknown processor` / `Unknown endianness` from `EABase/config/eaplatform.h`, or `atomic macro not implemented` in EASTL: EABase has no Emscripten branch. `cmake/BagiPlatformOptions.cmake` defines `EA_PLATFORM_SAMSUNG_TV` on the web (its one branch that takes the platform from a definition).
- Web, `error: invalid instruction` on `asm("BKPT 10")` in `EASTL/source/assert.cpp`: the EASTL debug break; `EASTL_DEBUG_BREAK_OVERRIDE=__builtin_trap` is defined on the web. The same message on `asm("yield")` or `asm("dmb ish")` means code that uses `eastl::atomic` or `eastl::cpu_pause()`: use `std::atomic` (EASTL's ARM versions are inline assembly, `TaskSystem/CLAUDE.md`, "Browser").
- Web, wasm-ld `--shared-memory is disallowed by <file> because it was not compiled with 'atomics' or 'bulk-memory' features`: an object was compiled without `-pthread` in a threaded build. `cmake/BagiPlatformOptions.cmake` puts it in `CMAKE_C_FLAGS` / `CMAKE_CXX_FLAGS` before the first `add_subdirectory`; a target that overrides those variables, or a build folder configured as single-thread and reused for the threaded one (use the `web-*` preset of the configuration you want: the build folder and the output folder `build/<preset>/bin` are separate per preset), would cause it.
- Web, a threaded start-up that hangs, or `pthread_create` fails with EAGAIN at start-up: the Web Worker pool is smaller than the number of threads that start before `main()` returns to the event loop (`BE_WEB_THREAD_POOL_SIZE` in `cmake/BagiWeb.cmake` must be `TaskManager::kMaxWorkerThreads + 1` or more; `-sPTHREAD_POOL_SIZE_STRICT=2` makes it an error, not a deadlock).
- Web, the smoke fails at (4) with `console error: ...` on a Release page: the engine wrote to stderr (the shell sends stderr to `console.error`; `ConsoleSink` sends only `Error` and above there). A line that is only information must not go to stderr (`CRTDebugHook` did); the Debug page has the one allowed line "Blocking on the main thread is very dangerous" (`--allow-console`).
- Web, the page runs but the loop is on `setTimeout` and not `requestAnimationFrame` (a Debug console warning "rendering without using requestAnimationFrame"): the renderer has no vsync; `WebGlRendererBackend` (swap interval 1) and `SDLRendererBackend` ask for it on the web.
- Web, the first build fails in `ports:` while retrieving `emdawnwebgpu`: emcc downloads that port (the WebGPU API, `ENGINE_WITH_WEBGPU`) from GitHub once per SDK into its cache and checks its hash; it needs the network then. `-DENGINE_WITH_WEBGPU=OFF` builds a page without it.
- Web, `cmake --preset web-release` stops with `The Emscripten SDK <version> is not installed in <folder>` (`cmake/toolchains/emscripten.cmake`): the SDK the engine pins is not on this machine. Run `python CI/scripts/setup_emsdk.py` from the engine root (`python engine/CI/scripts/setup_emsdk.py` in an app), in the background: it downloads about 2 GB once per machine. `--check` exits 0 when it is installed, `--where` prints the folder. A folder `external/emsdk` left from the old submodule is unused: delete it, and configure every `build/web-*` folder made before with `--fresh` (`cmake --preset <p> --fresh`): CMake keeps the toolchain file of a folder's first configure (`CMakeFiles/<cmake version>/CMakeSystem.cmake`), so such a folder goes on building with that SDK and fails with `include could not find ... external/emsdk/...` once it is gone. After a change of `EMSDK_VERSION` the toolchain file stops a folder of the old version with the same advice.

### Gotchas

Engine:

- The engine setup is `cmake/BagiEngine.cmake`. The root `CMakeLists.txt` and the apps' own repositories include it. A change there needs a configure, like any `*.cmake`.
- `compile_commands.json` lives in `build/<p>/`. Pass it to `tidy-fix` explicitly when several presets are configured: `--build-dir build/<p>`.
- The option `BE_WITH_EDITOR` (`AUTO` by default: the editor panels are built in Debug and left out of a single-config Release; `ON` / `OFF`; a web or Android build has them only with `ON`; presets `macos-release-editor`, `windows-msvc-release-editor`, `web-editor`, `android-editor`; `cmake/CLAUDE.md`, "The editor option") is a cache variable, so changing it is a configure (`cmake --preset <p> -DBE_WITH_EDITOR=ON`) and then a rebuild of everything that carries the definition (every engine and app target): sources are chosen at configure time and the definition `BE_WITH_EDITOR` is on every target. A Debug build ignores `OFF` with a configure WARNING. A configure prints `Editor: ENABLED` or `DISABLED`; `grep -c ViewportWidget build/<p>/compile_commands.json` is 0 in a build without the editor. Run `cmake --preset <p>` again without the flag afterwards, or the cache keeps the value.
- **`BE_WITH_EDITOR` inside one preset.** Each preset has its own `build/<preset>/lib`, so Debug and Release never mix. But `ninja` does not notice that a library was built with the other `BE_WITH_EDITOR`: the editor sources are in one and not in the other. After flipping that option in a build folder, delete `build/<preset>/lib/*.a` (on Windows the `lib` folder) before building; a stale `libRuntimeModule.a` / `libBECoreModule.a` alone is not enough. Symptoms of a mix: link errors for editor classes, or crashes and dozens of failures in `BagiEngineTests`.
- **The web build needs the SDK once per machine**, and a desktop cook of the shaders (`cmake --build --preset <host> --target <App>Cook`, then `-DENGINE_WEB_SHADER_DIR=build/<host>/cooked/<App>` on its configure; the page has no `slangc`). `python CI/scripts/setup_emsdk.py` clones emsdk at the tag `EMSDK_VERSION` (the only pin) into `~/.cache/bagi-emsdk/<version>` (Windows: `%LOCALAPPDATA%\bagi-emsdk\<version>`) and installs and activates it there (about 2 GB, a few minutes, idempotent: a second run prints that it is installed and does no network access; `--force` installs again; two runs at once take turns on a lock). No `--permanent`, no registry, nothing in the checkout. Every checkout, worker folder and app of the machine shares it and its Emscripten cache; a commit that pins another version installs that one beside it. The `web-*` presets find it through `cmake/toolchains/emscripten.cmake` with no `EMSDK` in the environment; they need only `ninja` on PATH. The default web presets are **threaded** (`-pthread`, a pool of Web Workers, `SDL_PTHREADS=ON`: the page needs cross-origin isolation, `tools/web/CLAUDE.md`); `web-release-single-thread` / `web-debug-single-thread` build the page without threads into `build/web-release-single-thread/bin` (or `web-debug-single-thread`), so the two configurations do not share a `lib/`.
- **The web build, end to end** (run on Windows 11 with emsdk 4.0.23 from the machine's folder and the machine's Playwright venv, 2026-12-12, by the entry `emsdk-cache-windows-check`; details and numbers in `tools/web/CLAUDE.md`): `python CI/scripts/setup_emsdk.py` (once per machine, background), `cmake --build --preset <host release> --target <App>Cook`, `cmake --preset web-release -DENGINE_WEB_SHADER_DIR=build/<host release>/cooked/<App>`, `cmake --build --preset web-release --target <App>` (background, about 2 minutes from scratch), `python tools/web/package.py build/web-release/bin dist`, `python tools/web/serve.py --root dist` for a person (http://localhost:8080; sends the COOP / COEP headers of a threaded page), and for the check the machine's Playwright venv (`python CI/scripts/setup_web_venv.py` once per machine, `--python` prints its interpreter) and `<that python> tools/web/tests/web_smoke.py --dist dist --expect-console "Initialized with \d+ worker threads"` (exit 0 passes, 77 means Playwright or the browser is missing; `BagiStress`'s default scene moves by itself, so check (3) fails with "cannot judge" there without `--no-click-check`; the recipe and the other runs are in `tools/web/CLAUDE.md`). Build the single-thread page with `web-release-single-thread` into `build/web-release-single-thread/bin` and package it with `--single-thread`. The editor page is preset `web-editor` with the same steps from `build/web-editor/bin`; serve it with `--host 127.0.0.1` and run the smoke with `--expect-console "Run mode: Editor" --allow-console "Blocking on the main thread is very dangerous"` (its check (3) may say "cannot judge" on an animated scene). The smoke needs a browser, so it is not a ctest and the loop does not run it.
- An app opens a window, so it is never started to check a build. The gtest executables open no window.
- **Test processes in state `UE` / `UNE` (macOS).** Seen on the Mac Pro (macOS 26.2, uptime of weeks, load 30+): gtest shards (`DemoTests`, `BagiEngineTests`, `Match3Tests`, `BagiSdlGpuTests`, even `railway logs`) that freeze in the kernel within seconds of start, in waves of 4 to 8 started in the same second under `ctest -j8`, all with parent 1; `sample` shows the main thread at one PC inside a test body or a plain accessor, every other thread idle. `python3 CI/scripts/stuck_processes.py [--under <dir>] [--json]` lists them (pid, age, command; exit 0 none, 1 some, 2 `ps` unreadable, 77 off macOS); `kill -9` does nothing, only a reboot clears them (they hold memory), and a `ctest` that waits on such a shard never ends. `DemoTests` makes no window and no GPU device, so it is not the window. A probe outside the repository did not reproduce it on 2026-12-09 (the pile of 55 was already there): A, 100 rounds of 8 copies of a 4-thread program over a 40 MB block, each `SIGKILL`ed at 0.1-3 s: no freeze; B, 20 rounds of 8 `DemoTests` shards (`GTEST_TOTAL_SHARDS=16`, `GTEST_SHARD_INDEX=0..7`) in the build folder, no kill: none; C, 20 rounds of B killed at 0.2-3 s and 20 more at 0.02-1 s: none; and 10 rounds of `ctest -R '^DemoTests\.' -j8`: none. So the fault is not shown to be the engine's: suspect the host (long uptime, memory pressure); after a reboot the probe can be rerun.

### Tests

Engine: `ctest --preset <p>` runs the gtest executables `BagiEngineTests`, `StressTests`, `DemoTests` and `PlayerTests` as shards (`<Exe>.Shard<k>`, `ENGINE_TEST_SHARDS` per executable, many cases in one process; a failing case, a crash and a re-run of one case: `.claude/rules/tests-module.md`, "Shards"; `-DENGINE_TESTS_PER_CASE=ON` makes one entry per case), `BagiVulkanTests` (one entry over the Vulkan drivers of the machine, with the validation layer where installed; Skipped without a driver: `tests-module.md`, "GPU tests"), `BagiSdlGpuTests` (the same over the SDL GPU drivers, on macOS Metal and Vulkan), `BagiStressControlSmoke` (headless) and `BagiStressControlSmoke.<backend>` (`sdl-gpu`, `vulkan`, `sdl-gpu-api`: hidden windows, Skipped without the backend), `BagiDemoControlSmoke`, `BagiPlayerControlSmoke` and `BagiStressScenario.*`, Python scripts that start the app `--headless` and play it over the control API, and `<Exe>ModelCheck` of every app executable, which runs `<Exe> --check-model` over each `.glb` under `assets/` of its content roots (no window). A smoke test is skipped (exit code 77) when its executable is not built. A `--target` list without the product (what the argument `tests` builds) builds no app, so add the product to run the smoke test. `BagiNewAppScript`, `BagiWebToolsScript` and `BagiTelemetryTool` run the unittest directories `tools/newapp/tests`, `tools/web/tests` and `tools/telemetry/tests`. The other Python tools have pytest tests of their own, not part of ctest: `.venv/bin/python -m pytest tools/control/tests tools/perf/tests`.

**Recorded runs.** `python3 tools/runlog/runlog.py build|test --preset <p> [...] [-- <cmake or ctest args>]` runs `cmake --build` or `ctest` as usual (output and exit code pass through) and queues a record for the todo store: time per ninja step and per gtest case, ccache hits, full or incremental, result. `TODO_RUNS=0` records nothing; a checkout with no store settings records nothing, and the record never waits for the service or changes the exit code; `--save-json <file>` writes the record and sends nothing. What is recorded and how to read it (`todo.py runs report slowest|flaky|failures --repo <name>`): `tools/runlog/CLAUDE.md`.

**Labels and presets.** The `be_add_*` helpers label their entries: `unit` (the gtest shards), `smoke` (control smoke tests and the checks of a built executable: `<Name>ThirdPartyNotices`, `<Name>ModelCheck`, `<Name>CookVerify`), `scenario` (scenario files and their QA replays); `native-watch` marks `BagiNativeFileWatch` (the real OS file watch, run in no preset: `ctest --test-dir build/<p> -L native-watch` for a change of the watch backends, `tests-module.md`); `extended` marks what only the full run needs, the hygiene checks among them (the list: `ctest --test-dir build/<p> -N -L extended`). Every test preset `<p>` has four siblings (mixins `test-*` of `CMakePresets.json`, so the apps get them too):

| Preset | Runs |
|--------|------|
| `<p>` | everything but `extended`: the everyday run of a developer and the loop |
| `<p>-all` | every test but `native-watch`: the full run (alltests, before a deploy, `sync`; on macOS and Windows of the profile preset too) |
| `<p>-fast` | the default set without `smoke` and `scenario` (no app is started) |
| `<p>-smoke` | `smoke` only, `extended` ones included |
| `<p>-scenarios` | `scenario` only |

A `-L` / `-LE` on the command line narrows a preset further and never widens it: `ctest --preset <p>-all -L extended` runs the extended set alone.

**Parallel run.** `ctest --preset <p>` runs 8 tests at once (`execution.jobs` 8 in `test-base` of `CMakePresets.json`; the app repositories get it through the included presets). `-j1` runs them one at a time, `-jN` sets another number; `CTEST_PARALLEL_LEVEL` does **not** override a preset. A control smoke test takes the `bagi_control_smoke` lock (no other test of that lock beside it; unit tests run beside it). With `ENGINE_TESTS_PER_CASE=ON` only (the shards are fixed `add_test` entries, nothing is rewritten when ctest starts), do not start several `ctest`s in one build folder at the same moment right after a build (`gtest_discover_tests` rewrites `<Exe>[1]_tests.cmake` and two writers corrupt it: delete `build/<p>/**/<Exe>*_tests.cmake` and run `ctest -N` once). Rules for a test that runs beside others: `.claude/rules/tests-module.md`.

**The profile preset.** `macos-profile` counts allocations, so the allocation checks of the tests run there. It is built without the editor, and `ctest --preset macos-profile` is expected to pass. The test sources over editor headers are not compiled there (`tests/CMakeLists.txt`), so nothing reports their cases as skipped: only a profile preset with the editor (`macos-profile-editor`, `windows-clang-profile-editor`) counts their allocations. What does compile there and needs the editor skips and says why (gtest's own output for a case, `ctest -V` for a step of a control smoke test). Its `-all` set lacks some entries, which are not registered there: what needs the editor (the smokes of the editor's packages, `tools/player/CLAUDE.md`, "Tests"; `BagiStressAttachSmoke`; `BagiEditorMcp*`), every test that starts `BagiDemo` with the control API, which that app does not serve there (`be_target_serves_control`; `BagiDemoControlRefused` checks the refusal instead), and `BagiNewAppBuild`, which would build a plain `macos-debug` app. `BagiHeadersStandalone` leaves out the editor's widget folders there.

The full run (`alltests`) runs `macos-profile-editor-all` too, on Windows `windows-clang-profile-editor-all` (`tools/alltests/CLAUDE.md`); the loop and the reviewer do not. `macos-profile` stays for measuring and for `/perf`.

**A run with a deadline.** `ctest --preset <p>` may be run as `python3 CI/scripts/run_ctest.py [--deadline <s>] -- --preset <p>` (default 1800 s, which never acts under a caller whose own timeout is shorter, such as an agent's Bash call of at most 600 s: set `--deadline` below the caller's timeout): ctest runs in a group of its own, the group gets `SIGKILL` at the deadline (on Windows `taskkill /T /F` ends the process tree), and on macOS the stuck processes of the checkout are named (exit 124; 125 when some are stuck, a reboot is due; otherwise ctest's own code; on SIGTERM, SIGHUP or (Windows) SIGBREAK to the script the group is killed too, exit 128 + the signal). Use it where nobody watches the run.

**The single-thread presets.** `macos-debug-single-thread` and `windows-clang-debug-single-thread` build the desktop with `ENGINE_SINGLE_THREAD` and without Vulkan, so without SDL GPU (the GPU tests run in the debug build): the task system has no worker, as on the web's single-thread page. `BagiNewAppBuild` is not registered there, as it would build a plain Debug app. Their test set is not green: a test that starts a thread or a program fails there, and an app started with `--control` stops, as the control server needs a thread, so every smoke and scenario that starts an app with `--control` fails.

**The machine's pool of jobs** is optional: the build never calls the todo store, and without the pool the parallelism is the default. On a machine where `tools/todo/buildslots.py install` ran, `MAKEFLAGS` naming a jobserver reaches: a todo worker (`worker.py start`); a Claude Code session started by hand, through the SessionStart hook of the tracked `.claude/settings.json`: one line, the same in the engine and in an app, that runs the engine's `.claude/hooks/bagi-session-start.sh`, which calls `buildslots.py session-env` (it reaches the Bash tool only, not PowerShell, is silent without the pool and leaves a session's own jobserver alone; ctest `BagiSessionHookCheck` names a checkout whose settings lack the line or still call the pool by themselves); the CMake builds of VS Code in a checkout hooked up by `install --project <checkout>` (`cmake.environment` of the git-ignored `.vscode/settings.json`). A build in a terminal is outside, unless its shell exports the `MAKEFLAGS` that `status` prints. Then `ctest` (3.29+) on macOS and Linux takes one token of it for each test beyond its first: a run then executes `min(-j, tokens + 1)` tests, so builds and test runs of the hooked-up checkouts share one budget, and four runs started at once do not start 32 tests. The preset's `-j` 8 stays the ceiling of one run (unlike Ninja, ctest keeps the jobserver with an explicit `-j`). Waiting for a token does not count against a test's timeout. A test executable started by hand, outside `ctest`, and every `ctest` on Windows (no jobserver client there) are outside the pool. `python3 tools/todo/buildslots.py status` shows the pools.

**Fuzzing** (`tests/Fuzz/CLAUDE.md`). The corpus of every fuzz target is replayed by `FuzzCorpusTest` in every preset, and mutated in the `extended` entry `BagiFuzzMutations`: `ctest --preset <p>-all -R Fuzz` (from `build/<p>`, `BAGI_FUZZ_ITERATIONS=2000000 bin/BagiEngineTests --gtest_filter='FuzzCorpus/*'` is a longer mutation run: a shard's entry runs the corpus with other cases, and the environment of `BagiFuzzMutations` wins over the shell's). Long runs are libFuzzer with ASan + UBSan, which needs Homebrew LLVM (`brew install llvm` once; Apple clang has no libFuzzer runtime). No GitHub workflow runs the commands below, they stay manual: the workflows run only the default preset, the two pytest suites and the test-count check (`tools/CLAUDE.md`, "GitHub workflows").

```bash
cmake --preset macos-fuzz                                              # never with Homebrew LLVM on PATH: the preset names the compiler
cmake --build --preset macos-fuzz --target BagiFuzzers BagiEngineTests # BagiFuzz<Name> go to build/macos-fuzz/bin
python3 tools/fuzz/run_fuzzers.py --seconds 60                         # every target over a copy of its corpus; exit 1 on a finding, 77 when nothing is built
ctest --preset macos-fuzz-all -R Fuzz                                  # the corpus test and its mutations under the sanitizers
.venv/bin/python -m pytest tools/fuzz/tests                            # the run script
```

**The shipped flags.** A shipped build has asserts and expects OFF, so an `ASSERT` on an input path compiles out and the code after it runs on the bad input. `macos-fuzz-shipped` is `macos-fuzz` with Release and those two OFF, in its own build folder; the commands are the same with the preset name (`--preset macos-fuzz-shipped` for the script), and the corpus test alone runs in the plain release preset:

```bash
ctest --preset macos-release-all -R Fuzz                               # BagiFuzzMutations; a longer run is the gtest_filter line of "Fuzzing"
cmake --preset macos-fuzz-shipped && cmake --build --preset macos-fuzz-shipped --target BagiFuzzers BagiEngineTests
python3 tools/fuzz/run_fuzzers.py --preset macos-fuzz-shipped --seconds 60   # 180 before a release
ctest --preset macos-fuzz-shipped-all -R Fuzz
```

No GitHub workflow runs these commands either: run them by hand.

Findings land in `build/<preset>/fuzz-artifacts/`, never in the repository; the script prints how to minimize one and add it as `fix-<what>`. Running all of `BagiEngineTests` under the sanitizers is the next paragraph.

**Sanitizers** (`cmake/CLAUDE.md`, "Sanitizers and fuzzing"). `macos-asan` builds the whole engine, vendored code and SDL included, with AddressSanitizer + UBSan on the ordinary Debug toolchain (Apple clang, asserts and expects ON: an assertion is a finding too); `macos-fuzz` is RelWithDebInfo on Homebrew LLVM with libFuzzer, and its corpus test runs in both. A report stops the process (`-fno-sanitize-recover`), so it fails its test; a control smoke fails when the app it starts reports. By explicit name or for a QA request only:

```bash
cmake --preset macos-asan
cmake --build --preset macos-asan --target BagiEngineTests StressTests DemoTests PlayerTests BagiStress BagiDemo BagiPlayer   # no target: also the room server and its probe; about 8 minutes from scratch
ctest --preset macos-asan                                                          # the engine set: about 150 to 220 s at -j8 (macos-debug: about 70 s)
```

The test preset sets `ASAN_OPTIONS=detect_stack_use_after_return=1:strict_string_checks=1:suppressions='<root>/cmake/sanitizers/asan.supp'` and `UBSAN_OPTIONS=print_stacktrace=1`; to run one executable by hand (or `ctest --test-dir`), export the same with the absolute path, from the repository root: `ASAN_OPTIONS="detect_stack_use_after_return=1:strict_string_checks=1:suppressions='$PWD/cmake/sanitizers/asan.supp'" UBSAN_OPTIONS=print_stacktrace=1 build/macos-asan/bin/BagiEngineTests --gtest_filter=<test>`. Apple's runtime has no leak detector, so there are no leak findings. The silenced findings are vendored files, listed with their reasons in `cmake/sanitizers/ignorelist.txt` (compile-time: UBSan's runtime `suppressions` do not apply under `-fno-sanitize-recover`); reports of ASan's run-time interceptors out of a system library are in `cmake/sanitizers/asan.supp`. A line of either names the library, the report text and why it cannot be fixed here, and an engine finding is fixed instead. An app that includes the presets gets `macos-asan` and builds its tests with it from its own root (its own `.claude/rules/build-project.md` says so).

Windows, `windows-clang-asan` (LLVM 19 on `PATH`; run on Windows 11, 2026-11-14, by the entry `windows-asan-preset`):

```bash
cmake --preset windows-clang-asan
cmake --build --preset windows-clang-asan --target BagiEngineTests StressTests DemoTests PlayerTests BagiStress BagiDemo BagiPlayer
ctest --preset windows-clang-asan
```

No `-D` is needed: the mixin `asan-windows-crt` makes the build static (`CMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded`, `ENGINE_STATIC_SDL=ON`, the SDL_image codecs static), because the ASan runtime for `/MD` fails every DLL link with `duplicate symbol: malloc` and the static one refuses an `/MD` object; the executables need no ASan DLL. Under ASan the executables reserve a larger main-thread stack (`be_link_engine`): its frames outgrow 8 MB before Luau's limit of nested C calls ends a script's endless recursion. The child of the crash-report tests (`TelemetryCrashTest`) runs with `handle_segv=0`, else ASan's handler of an access violation ends it before the engine's filter writes the report. Timing with other workers running (14 cores): configure 1.6 min, build of those three targets (about 1050 steps) 3.2 min, `ctest` (4472 tests, `-j8`) 3.4 min. The test preset has no `detect_stack_use_after_return` (on Windows `TaskSystemTest.ConcurrentStartAndCancelKeepStatusConsistent`, 20000 threads, runs out of commit memory: `failed to allocate FakeStack (error code: 1455)`). A report is a finding as on macOS, and the same ignore list applies (its `miniz.h` line has `*` for the separator, as the Windows path has a backslash there). The default ctest passes after a full build; the smoke tests skip when their executables are not built. Under a loaded `-j8` a few timing-sensitive cases fail once and pass alone and in the next full run: rerun a failed name before calling it a finding. An app that includes the presets takes the same preset from its own root (`cmake --preset windows-clang-asan`; Chess: configure 2.0 min, `BagiChess ChessTests BagiChessUci` 1.9 min, `ctest` 2.8 min, all 1374 tests pass, no report). No GitHub workflow runs these commands or the other sanitizer commands: they stay manual.

**Thread sanitizer** (`cmake/CLAUDE.md`, "Sanitizers and fuzzing"). `macos-tsan` builds the whole engine, vendored code and SDL included, with ThreadSanitizer (RelWithDebInfo, asserts and expects ON, no editor). A report does not stop the process: it ends with an error (an abort on macOS), so its test fails even when every case passes. By explicit name or for a QA request only:

```bash
cmake --preset macos-tsan
cmake --build --preset macos-tsan --target BagiEngineTests StressTests DemoTests PlayerTests BagiStress BagiDemo BagiPlayer   # a full build of its own
ctest --preset macos-tsan-fast                                                      # macos-tsan adds the smoke and scenario tests
```

`macos-tsan`, `macos-fuzz` and `macos-profile` are RelWithDebInfo without the editor, so only an app declared `CONTROL_SERVER` serves the control API there (`be_target_serves_control`): BagiDemo's control smoke and its scenario, equivalence and guide-script tests are not registered in them.

The test preset sets `TSAN_OPTIONS`. To run one executable by hand, from the build folder (a wrong path stops the process at its start):

```bash
cd build/macos-tsan && TSAN_OPTIONS="suppressions='$(cd ../.. && pwd)/cmake/sanitizers/tsan.supp'" bin/BagiEngineTests --gtest_filter='TaskSystem*:TaskManager*:TaskScheduler*:ThreadPool*:ParallelFor*:TaskMemory*:TaskAllocation*:TaskLabel*:EventAwaiter*:Threading*'
```

`cmake/sanitizers/tsan.supp` takes only vendored, SDK and system code, under the rules in its header. A report depends on which threads met, so a finding may show in one run of several: repeat a run before calling a fix proven. The first runs (macOS, 2026-11-26) found races only in `TaskAllocationTest` and `TaskMemoryTest` (a job's count without a release, so the case reused its stack unordered), fixed there; after that `macos-tsan` ran clean. An app that includes the presets takes `macos-tsan` from its own root.

**Coverage** (`cmake/CLAUDE.md`, "Coverage"). `macos-coverage` builds the whole engine, vendored code and SDL included, with Clang's source-based coverage (Debug, ccache off). By explicit name or for a coverage request only:

```bash
cmake --preset macos-coverage
cmake --build --preset macos-coverage --target BagiEngineTests StressTests DemoTests PlayerTests BagiStress BagiDemo BagiPlayer   # a full build of its own
python3 CI/scripts/coverage_report.py --root . --reset                                  # delete the profiles of earlier runs
ctest --preset macos-coverage                                                           # unit, smoke and scenario tests
python3 CI/scripts/coverage_report.py --root .                                          # summary.txt and html/index.html
```

Every run of an instrumented executable adds a profile to `build/macos-coverage/profraw`, so a QA replay, a smoke or an executable started by hand between the reset and the report counts too, for example `python3 tools/qa/bagi_qa.py replay --exe build/macos-coverage/bin/BagiStress --invariants tools/stress/qa/invariants.py <scenario>`. The report goes to `<system temp>/bagi-coverage/<checkout folder>-macos-coverage/`, the script prints both paths (`--out` names another folder, outside every git work tree). Left out: `external/`, the vendored modules, generated code, the build folder and every `tests/` (`--include-tests` keeps those). Limits: a killed or crashed process writes no profile; a source that no instrumented executable links is absent from the report, not shown as 0 %; a profile from before a rebuild does not match the new binaries (the script warns), so reset first. `llvm-cov`'s `functions have mismatched data` is expected here: a function that one executable does not use leaves an empty record (`hash = 0x0` with `-dump`) beside the counted one of another. A full run leaves some hundreds of MB of profiles until the next reset. Exit codes of the script: 0, 1 an llvm tool failed, 2 a bad argument, 77 nothing to report. The tests of the script: `.venv/bin/python -m pytest CI/scripts/tests/test_coverage_report.py CI/scripts/tests/test_instrumentation_cmake.py`. An app takes `macos-coverage` from its own root (`python3 engine/CI/scripts/coverage_report.py --root .`). There is no Windows or Linux preset.

Timings, `ctest --preset macos-debug` on a warm Debug build, Mahjong row 2026-11-08, Apple M4 Pro (14 cores), **shared with other todo-loop workers** (load average about 5 to 12 before each run, so the numbers move by a few seconds between runs; read them as a factor, not as a benchmark). Wall time of three runs, interleaved (the engine row: one run per column, taken after the apps left the engine):

| Set | `-j1` | `-j4` | `-j8` (preset) | `-j14` |
|-----|-------|-------|----------------|--------|
| Engine: `BagiEngineTests` + `StressTests` + `BagiStressControlSmoke` + `BagiStressScenario.*` (4385 tests, 3 disabled), re-measured 2026-11-14, one run each | 472 s | | 73 s (the first run after the build) | |
| Mahjong: `MahjongTests` + `BagiMahjongControlSmoke` (630 tests, an app repository) | 49.7 / 50.1 / 49.7 s (median 49.7) | | 8.1 / 8.4 / 7.7 s (median 8.1) | |

About 6 to 8 times faster with 8 jobs (Mahjong set 6, engine set 6.5). 14 jobs (all cores) was a further 25 % on this machine on the old engine set (1455 tests, 7.8 s against 10.3 s) but leaves nothing for other work and does not suit a smaller one, so the preset keeps 8. Stability, measured on that old set and on the Mahjong set: `ctest --preset macos-debug --repeat until-fail:10` passed 10 times in a row (14550 and 6300 test runs); not repeated for the 4385 tests.

### Windows check

Windows is built by the job `windows-tests` of `pipelines.toml` and, started by hand only, by the GitHub workflow `.github/workflows/windows.yml`: the workflow configures and builds `windows-clang-debug`, runs its default tests and the pytest suites `tools/control/tests` and `tools/todo/tests`, and checks the number of tests (`CI/scripts/check_test_count.py`), on a runner without a GPU or a screen; the list below stays for the rest (`-all`, ASan, the editor charter, a window, the web build, an app). After a change that can behave differently there (the toolchain, files, processes, sockets, paths in a tool, coroutines), and before a release, a person or an agent at a Windows PC goes through this list, in Git Bash, `python` being `.venv/Scripts/python.exe` (an app: `engine/.venv/Scripts/python.exe`):

1. A new clone with its submodules and `CI/setup_venv.bat --no-login`: ends with `[OK]`, `git status` stays clean.
2. `cmake --preset windows-clang-debug`, the build and `ctest --preset windows-clang-debug-all`, in the engine and in an app. In the engine also `python CI/scripts/run_python_suites.py`: the pytest suites of `artgen`, `common`, `export`, `mobile` and `CI/scripts`, which of the CI only the job `windows-tests` of `pipelines.toml` runs.
3. `ctest --preset windows-clang-asan` after its build: the heap of Windows shows what macOS does not (a block freed with another alignment, a coroutine frame).
4. The editor: `python tools/stress/qa/editor_charter.py --exe build/windows-clang-debug/bin/BagiStress.exe --out <a folder outside the repositories>` exits with 0.
5. The app in a window: it opens, draws, takes the mouse and closes.
6. The web build: the desktop cook of the shaders, `cmake --preset web-release -DENGINE_WEB_SHADER_DIR=<the cook>`, the build, and the app's browser smoke.
7. Only when `cl` matters: `windows-msvc-debug` and its ctest.

A build that stops with no process busy: look for a compiler the memory watchdog of `buildslots` left suspended (`~/.claude/todo/buildslots/buildslots.log`, a `froze` with no `thawed`).

### Local overrides

Engine: `CMakeUserPresets.json` (git-ignored) holds per-machine settings. It may inherit from the shared presets, but it needs its own build preset to appear in CMake Tools:

```json
{
    "version": 6,
    "configurePresets": [
        {
            "name": "macos-debug-local",
            "inherits": "macos-debug",
            "cacheVariables": {
                "VULKAN_SDK": "/Users/me/VulkanSDK/1.4.363.0/macOS"
            }
        }
    ],
    "buildPresets": [
        {
            "name": "macos-debug-local",
            "inherits": "macos-debug",
            "configurePreset": "macos-debug-local"
        }
    ]
}
```

`VULKAN_SDK` is only needed when `glslc`, `slangc` or `spirv-cross` is not on PATH. ccache needs no preset: the build uses it by itself when it is installed (`ENGINE_CCACHE`, `cmake/BagiCompilerCache.cmake`; `-DENGINE_CCACHE=OFF` switches it off). To share hits between checkouts (the main one and the worker folders; other apps on the machine too) set once per machine, in `~/.ccache/ccache.conf` (Windows: `%USERPROFILE%\.ccache\ccache.conf`, or the file `CCACHE_CONFIGPATH` names), `base_dir = <the folder that holds all your checkouts>` and `hash_dir = false`; that covers every preset and every app (base_dir is read at configure time: configure again after editing it). Without it a configure says so in one status line and shares nothing; the worker folders get the same by themselves (`worker.py` exports `ENGINE_CCACHE_BASE_DIR`, which CMake reads as the default of the `-D` of the same name). Paths in `__FILE__`, diagnostics and debug info are then relative to the build folder, so ctest runs from `build/<preset>`; an object restored from another checkout's cache names that checkout's folder as its compilation directory, so the debugger finds the sources there (breakpoints by file and line still resolve; `settings set target.source-map <the other folder> <this one>` in lldb, `sourceMap` in CodeLLDB). A checkout of another commit misses only the objects whose headers differ. The PCH itself is never taken from the cache (it names the files of the checkout that built it); the objects that use it are (`cmake/BagiCompilerCache.cmake`). `python3 tools/ccache/ccache_share.py probe --work <scratch outside any repository> --preset macos-debug --targets BagiEngineTests --expect-hit-rate 0.98` proves it on this machine in two throw-away copies with an isolated `CCACHE_DIR` (never the owner's cache); run it in the background, a cold build takes minutes. The web build is covered the same way (`--preset web-editor --targets BagiDemo`; the SDK has to be installed: `python CI/scripts/setup_emsdk.py`) and needs no setup of its own: on macOS and Linux it goes through ccache by itself, none on a Windows host. Web objects are not shared between checkouts at different depths when the Emscripten SDK sits inside `base_dir` (the default folder does, for a `base_dir` of the home folder): emcc passes the SDK's `--sysroot` as an absolute path, ccache rewrites it relative to the build folder, and the two differ. On Windows the same with `python`, `--preset windows-clang-debug` and a short scratch such as `D:\cc\p`; the Clang presets use `cmake/BagiCcacheLauncher.py` (a Python that runs is needed, else the build has no ccache), the MSVC-frontend presets use no ccache, and the checkout path must spell the drive letter as Windows does (`D:`, not `d:`).

On Windows the same with the default Windows preset: `"inherits": "windows-clang-debug"` (its own `build/<name>/` comes from `base`).

### VS Code

Engine, for explaining to the user. With the CMake Tools extension (`cmake.useCMakePresets: always` is set in the workspace):

- **CMake: Select Configure Preset** and **CMake: Select Build Preset** pick the preset (also in the status bar).
- **CMake: Configure** / **CMake: Delete Cache and Reconfigure** are the configure step of the `build` skill. **Build** (F7) is the build step.
- F5 runs a debug configuration; its `program` is `${command:cmake.launchTargetPath}` and it builds first via the `CMake: build` task.

## Presets by purpose

Read by the skills `build`, `qa` and `perf` when a request names what the build is for and not a preset. An app fills every row, `none` where it has no preset for it. The commands of the three diagnostic rows are in "Tests", the paragraphs "Sanitizers", "Thread sanitizer" and "Coverage".

| Row | Purpose | When it is used | Engine value, macOS | Engine value, Windows |
|-----|---------|-----------------|---------------------|-----------------------|
| everyday | build, test and play a change | no purpose is named: the `build` skill's default, the loop, the reviewer, `/qa` | `macos-debug` | `windows-clang-debug` |
| release measure | numbers that are compared with a baseline | `/perf` (the field `preset` of `perf-project.md`) | `macos-release` | `windows-clang-release` |
| profile | where the time and the allocations go (a trace, the profiler) | a profile build, `/perf-investigate` (the field `profilePreset`) | `macos-profile` | `windows-clang-profile-editor` |
| sanitizer | memory errors and undefined behaviour | "under the sanitizers", AddressSanitizer, UBSan | `macos-asan` | `windows-clang-asan` |
| threads | data races | "under the thread sanitizer", a race | `macos-tsan` | none |
| coverage | which code the tests or a session ran | "coverage" | `macos-coverage` | none |

## Build folders of a worker

A worker folder keeps only the default preset of its OS (`macos-debug`, `windows-msvc-debug`, `windows-clang-debug`; the script's list): every other `build/<preset>` (fuzz, profile, rmlui, release, web, tsan, ...) is about 10 GB and, left behind, piles up per worker. ccache is shared between the checkouts (`Local overrides`), so a rebuild after the removal is cheap. The developer and the reviewer of an entry leave the presets they configured: another session may be building in them. The loop's conductor runs `python3 CI/scripts/prune_build_presets.py --root <R>` (and `--root engine` in an app) at the end of the entry, before `todo review` (`todo-project.md`, "Build folders"). The script touches only direct children of `build/` that hold a `CMakeCache.txt`, skips a folder Ninja is using and any symlink, and has `--dry-run`. Never run it in the owner's own checkout: its folders are for `stale-build-sweeper`.

## Format

Fields the `clang-format` skill reads (the `strip-pch-includes` skill uses `Python` and `Format scope` too). An app fills every row.

| Field | Meaning | Engine value |
|-------|---------|--------------|
| Python | the interpreter `<py>`. The two scripts use only the standard library, so no venv is needed; `uv run python` also works. A repository may name its venv interpreter instead (an app on Windows: `engine\.venv\Scripts\python`) | `python3` (Windows: `python`) |
| `<engine>` and `<R>` | the values of the two terms for the default run | `.` and `.` (so `--root .`, which is also the scripts' default here) |
| Format scope | the folders `--all` covers (also for `strip-pch-includes`) | `src/`, `config/`, `tools/stress/`, `tools/demo/`, `tools/player/`. The engine's own `tests/` is **not** covered by `--all` (`--changed` formats it) |
| Ignore file | the `.clang-format-ignore` in the root of `<R>`: required, one path or prefix per line, `#` comments, not merged with a default | `external/`, `build/`, `.venv/`, the vendored modules under `src/Modules/` (EABase, box2d, JoltPhysics, Luau, fmt, imgui, pugixml, RmlUi, tracy, basisu, Vulkan), `src/Modules/BECore/pch.h`, `src/Modules/BECore/Assert/StackTrace.cpp`. `BECore` itself is project code and is formatted |
| `--root` | never left out where it matters | a default in the engine repository; **required in an app**, because without it the scripts format the engine |
| Setup | the script that makes a checkout ready | `CI/setup_venv.sh`, `.ps1`, `.bat`, see "Setup" |

The commands, written with the engine values (run from the repository root):

```bash
python3 CI/scripts/format_sources.py --changed --root .
python3 CI/scripts/format_sources.py --all --root .
```

For engine work done from an app checkout (`<R>` = `engine`), run them from `engine/` with these same values and the rules file of `engine/`.

`clang-format` lookup (the script prints the binary and the version it chose): `PATH`, `LIBCLANG_PATH`, `.venv` of `<R>` and of the engine, then on macOS Homebrew LLVM (keg-only, not on `PATH`) and Xcode. `--changed` skips untracked files (it reads `git diff --name-only HEAD`), so a new file is formatted by a direct call with `--style=file` (the `clang-format` skill shows the line). Homebrew LLVM goes on `PATH` for that one command only, never for `cmake --preset`. The todo-developer agent (step 5) uses the same commands.

## Strip PCH includes

Fields the `strip-pch-includes` skill reads (it shares `Python`, `Format scope` and the ignore file with "Format"). An app fills every row.

| Field | Meaning | Engine value |
|-------|---------|--------------|
| PCH | the header whose includes are dropped from sources; always the engine's, relative to `<engine>` | `src/Modules/BECore/pch.h` (the script's default) |
| Strip example dir | a bounded folder of `<R>` for the dry run and the first real pass | `src/Widgets` (also `src/Modules/BECore`, which the script does not exclude) |
| After a pass | what to build and run to validate the scope | `cmake --build --preset <p>` (the `build` skill), then `ctest --preset <p>`; `BagiEngineTests` for engine code, `StressTests` for `tools/stress`, `DemoTests` for `tools/demo`, `PlayerTests` for `tools/player` |

The commands, written with the engine values:

```bash
python3 CI/scripts/strip_pch_includes.py --dry-run --changed --root .
python3 CI/scripts/strip_pch_includes.py --dry-run --all --root . --dir src/Widgets
python3 CI/scripts/strip_pch_includes.py --all --root . --dir src/Widgets
```

The order stays: dry run, a bounded folder, the build and the tests, then a wider scope.

The script strips **source files only** (`.cpp .cc .cxx .c .mm`); a header is skipped and counted in the output. A header has to include what it uses and compile alone ("Includes", `check_headers.py`), and stripping the PCH's includes from it would undo that.

The decision (`include-hygiene`, slice 4): the script stays, for `.cpp` only, and is no guard of correctness (`check_headers.py` is). The PCH is the implicit set a `.cpp` may use (`BECore/pch.h`; test targets reuse `BagiTestPch`, the same plus `gtest/gtest.h`), and the script keeps a `.cpp` from repeating it; the PCH stays (figures: `cmake/CLAUDE.md`, "Compile-time measurement"). An app's own `.cpp` files may keep relying on it and keep running the script (`<R>` = the app).

## Includes

`#include "..."` only for a `.cpp` / `.mm` / `.c` including its own header (`Foo.cpp` -> `"Foo.h"`, no folder in the quotes); every other include is `<...>` from an include root. A quoted include is looked up first in the folder of the including file, so one header gets two spellings and the include roots are bypassed.

| Field | Engine value |
|-------|--------------|
| Include roots | `src`, `src/Modules`, the `src/` of a module (`<RemoteControl/WebSocketUrl.h>`); a test helper through the `tests/` root (`<BECore/Rooms/TestClient.h>`); an app adds its own `src/` |
| Check | `python3 CI/scripts/check_includes.py --root .` (in an app: `python3 engine/CI/scripts/check_includes.py --root .`, with `--exclude <path>` for the app's own vendored code); ctest `BagiIncludeStyle` in the engine. It also keeps `<windows.h>` / `<winsock2.h>` out of headers and after a `#define NOMINMAX` in a source: their `min` / `max` macros break `std::numeric_limits<T>::max()` in every header that follows |
| Types check | `python3 CI/scripts/check_types.py --root . --baseline CI/types_baseline.txt` (in an app: `python3 engine/CI/scripts/check_types.py --root . --exclude <own vendored> [--baseline <file>]`); ctest `BagiTypesCheck` in the engine. Raw `std::` / `eastl::` types and allocating calls (the rule table is at the head of the script); a real boundary says `//-NoStd: <why>`. The baseline file lists the hits other entries own and only shrinks: a new hit is fixed or marked, never added with `--update-baseline`; `--allow <folder>:<rule>[,<rule>]` allows rules in a folder (`tests` allows regex, string streams and their includes, raw locks and `std::thread` by default; `BECore/Threading` allows the last two). Threading primitives (`std::mutex`, `std::thread` and the like) are in the table: the advice names `Mutex` / `Thread` |
| Pool strings check | `python3 CI/scripts/check_pool_strings.py --root . --allowlist CI/pool_strings_allowlist.txt` (in an app: `python3 engine/CI/scripts/check_pool_strings.py --root . --allowlist <its file> [--exclude <own vendored>]`); ctest `BagiPoolStrings` in the engine. Rules by id (`PoolString/CLAUDE.md`, "Constants in code"): `literal` (a literal text in `PoolString::Intern(` / `Find(`), `duplicate` (one text through `_intern` in two files), `loose` (more than two loose `_intern` in a source file), `header` (a loose `_intern` in a header); test files are exempt from the last three. Every allowlist row carries a reason, and a row that matches nothing fails |
| Standalone headers | `python3 CI/scripts/check_headers.py --root . --build build/<p> --exclude src/Modules/RmlUiHost --exclude tests/RmlUiHost` (the two excludes only in a build without `ENGINE_UI_RMLUI`, as the ctest has them; in an app: `python3 engine/CI/scripts/check_headers.py --root . --build build/<p> --exclude engine`, with `--baseline <file>` of its own while it has failing headers; a submodule is skipped by its `.git` too); ctest `BagiHeadersStandalone` in the engine. A build without the editor (`macos-profile`) is checked through `ctest --preset <p>-all -R BagiHeadersStandalone`, which leaves out the editor's widget folders too |

**A header includes what it uses and compiles alone; the PCH is for `.cpp` files** (`strip_pch_includes.py` leaves headers alone). `check_headers.py` compiles every header by itself (`-fsyntax-only -x c++-header`, no `-include`, no PCH) with the flags of the nearest translation unit in `<build>/compile_commands.json`. Every failing header fails the check (the engine has no baseline file). An app may keep a baseline of its own while it fixes its headers (`--baseline <file>`): a header that fails and is not listed is `new:`, a listed one that passes is `fixed:` and fails the run until its line is deleted, so the list only shrinks (`--update-baseline` rewrites it; the diff is deleted lines only). A fragment by design (included inside another file, an X-macro list, a generated one) is an `--exclude` with its reason, never a baseline line. The check runs on the compiler of the build (clang or gcc; exit 77 and a skip for MSVC `cl` or without `compile_commands.json`); a module that the build does not compile has no flags there and is excluded (RmlUiHost: excluded without `ENGINE_UI_RMLUI`, checked by the same ctest in `macos-rmlui-debug`). The check runs on `macos-debug`; another platform can show other failures.

`clang-format` leaves the own header first and sorts the rest as one block.

## Setup

`CI/setup_venv.sh` (macOS, Linux), `CI/setup_venv.ps1` and `CI/setup_venv.bat` (Windows; the `.bat` only starts the `.ps1`) make a checkout ready. `!start.command` and `!start.cmd` in the root are the double-click entries: thin wrappers that run the script with the same arguments and keep the window open. Idempotent, in this order:

1. `.venv` when it is missing (`uv venv` when `uv` is installed, else `python3 -m venv`); an existing one is left as it is.
2. `requirements.txt` and `tools/control/requirements.txt` into it (`uv pip` or `pip`).
3. A check that `jinja2`, the only import of the reflection generator, works in the venv; the script fails otherwise.
4. Windows only: the tools of the build (`cmake`, `ninja`, `clang++`, `glslc`, the MSVC libraries), a `python3` that is the Store's stub and tracked symbolic links that git wrote as text files. The links are made again when Developer Mode is on; the rest is told, never installed.
5. The todo sign-in offer: nothing when a sign-in file, `TODO_API_URL` in the environment or a `TODO_API_URL` line in `.env` (the engine's, in an app also the app root's) exists; else it prints the `todo.py login` command and, on a terminal only, asks for the address and runs it.

`--no-login` (the `.ps1` also takes `-NoLogin`) skips step 5. The script never asks for, reads, prints or stores a token and never writes `.env`. An app's own `CI/setup_venv.*` calls the engine's script (`NEW_APP.md`). The `PyQt6` of the meta-generator GUI is not installed by it: `CI/meta_generator/requirements.txt` by hand.
