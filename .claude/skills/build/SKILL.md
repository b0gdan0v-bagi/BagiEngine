---
name: build
description: Builds the app of this repository through CMakePresets.json (the same presets VS Code CMake Tools uses). Picks the preset for this OS, runs configure only when needed, builds, and reports errors with file:line. Use when the user asks to build, compile, rebuild, configure, switch Debug/Release, or says the project does not build.
---

# Build

Builds the app executable and the gtest executables with `CMakePresets.json` from the repository root. Each preset builds into its own `build/<preset>/` directory.

## Rules file first

Read `.claude/rules/build-project.md` of the repository you run in before anything else. This skill is the same text in the engine repository and in an app that carries the engine as the submodule `engine/`; the rules file says what differs. Terms (defined there): `<product>` (the app executable), `<tests>` (the test targets), `<R>` (the repository to build: `.` by default, `engine` only for engine work done from an app checkout, then run everything from `engine/` with the rules file of `engine/`), `<engine>` (`.` or `engine`: the folder with `CI/` and `cmake/`). Paths below are relative to `<R>`.

## Arguments (all optional)

| Argument | Effect |
|----------|--------|
| `debug` / `release` | Build type. Default: `debug`. |
| `clean` | Add `--clean-first` to the build. |
| `configure` | Force a configure step. |
| `tests` | Build only `<tests>` (`--target <tests>`) instead of everything. Run the tests afterwards only when asked: `python3 <engine>/tools/runlog/runlog.py test --preset <p>` (the same as `ctest --preset <p>`, recorded). |
| `<preset name>` | Use this preset as-is; skip auto-selection. |
| a purpose ("under the thread sanitizer", "coverage", "profile build") | The preset of that row of "Presets by purpose" (step 1). |

## Presets

The presets are the engine's. An app includes them through its own `CMakePresets.json`, so the table holds in both.

| Preset (configure + build + test) | Host | Toolchain |
|----------------------------|------|-----------|
| `macos-debug`, `macos-release` | macOS | Clang + Ninja |
| `macos-rmlui-debug`, `macos-rmlui-release` | macOS | Clang + Ninja, with `ENGINE_UI_RMLUI=ON` (RmlUi host and its tests, which are part of the engine's own test executable). The executables land in `build/<preset>/bin`, like every preset's |
| `windows-clang-debug`, `windows-clang-release` | Windows | Clang + Ninja: **the default on Windows** |
| `windows-msvc-debug`, `windows-msvc-release` | Windows | MSVC (`cl`) + Ninja: only by explicit name |
| `macos-debug-single-thread`, `windows-clang-debug-single-thread` | macOS / Windows | `Debug` with `ENGINE_SINGLE_THREAD` (no worker threads, as the web's single-thread page) and without Vulkan and SDL GPU: only by explicit name, a full build of its own; its test set is not green (`.claude/rules/build-project.md`, "Tests") |
| `macos-release-editor`, `windows-msvc-release-editor` | macOS / Windows | The same toolchains as the plain Release presets, with `BE_WITH_EDITOR=ON` (the editor panels and their tests in a Release build; a plain Release build leaves them out) |
| `macos-profile` | macOS | Clang + Ninja, `RelWithDebInfo` with `ENGINE_PROFILER` and `ENGINE_PROFILER_ALLOC` on, no editor, asserts off: the build to measure with (`--trace=<file>`). Only by explicit name |
| `macos-profile-tracy` | macOS | `macos-profile` plus `ENGINE_PROFILER_TRACY=ON`: the vendored Tracy client is the default backend (a Tracy viewer of the same version connects). Only by explicit name |
| `macos-profile-editor` | macOS | `macos-profile` plus `BE_WITH_EDITOR=ON`: the editor and its ImGui Profiler panel in an optimized build (Ctrl+Shift+E, then Ctrl+Shift+P). Only by explicit name |
| `macos-release-stats`, `windows-clang-release-stats` | macOS / Windows | `Release` plus `ENGINE_PROFILER_STATS=ON`: the light profiler (zones into the frame ring, the overlay, the trace export) with allocation counting. Only by explicit name |
| `windows-clang-asan` | Windows | Clang + Ninja, `Debug` build type with the static release CRT and a static SDL, AddressSanitizer + UBSan. Only by explicit name or for a QA request: a full build of its own (`.claude/rules/build-project.md`, "Sanitizers") |
| `macos-asan` | macOS | Clang + Ninja, `Debug` with AddressSanitizer + UBSan on all code, asserts on. Only by explicit name or for a QA request ("run the tests under the sanitizers"): a full build of its own, and the tests take about 3 times as long as in `macos-debug` (`.claude/rules/build-project.md`, "Sanitizers") |
| `macos-tsan` | macOS | Clang + Ninja, `RelWithDebInfo` with ThreadSanitizer on all code, asserts on, no editor. Only by explicit name or for a QA request ("run the tests under the thread sanitizer", a data race): a full build of its own, and the tests take longer than in `macos-debug` (`.claude/rules/build-project.md`, "Thread sanitizer") |
| `macos-coverage` | macOS | Clang + Ninja, `Debug` with source-based coverage on all code (`ENGINE_COVERAGE`), no ccache. Only by explicit name or for a coverage request: a full build of its own; the report is `python3 <engine>/CI/scripts/coverage_report.py --root .` (`.claude/rules/build-project.md`, "Coverage") |
| `web-debug`, `web-release` (threaded, the default), `web-debug-single-thread`, `web-release-single-thread`, the Release stats pair `web-release-stats` / `web-release-single-thread-stats` (the profiler on, `ENGINE_PROFILER_STATS`), and `web-editor` (`web-debug` with the editor panels; the page starts in Editor mode and is never served open) | any | Emscripten + Ninja, the browser build (`<product>.html`, in `build/<preset>/bin`; the single-thread presets have a binary dir of their own, so their libraries never meet the threaded ones): only by explicit name, build only (no test preset; the editor only in `web-editor`). No environment variable: the SDK is installed once per machine by `python <engine>/CI/scripts/setup_emsdk.py` (`--check`: is it installed; about 2 GB, run it in the background). Only `ninja` on PATH is needed, and the page has no shader tools, so a desktop build cooks the shaders first (`cmake --build --preset <host release> --target <product>Cook`; `tools/web/DEPLOY.md`): `cmake --preset web-release -DENGINE_WEB_SHADER_DIR=build/<host release>/cooked/<product>`, then `cmake --build --preset web-release --target <product>`; to see it run: `python <engine>/tools/web/package.py build/web-release/bin dist`, then `python <engine>/tools/web/serve.py --root dist` (http://localhost:8080) or the browser smoke (`tools/web/tests/CLAUDE.md`, "The browser smoke") |

Presets for other hosts are hidden by `condition`, so `cmake --list-presets` shows only what works here.

## Workflow

Run everything from the root of `<R>`.

1. **Pick the preset.**
   - An explicit preset name wins.
   - Otherwise a request by purpose ("under the thread sanitizer", "under the sanitizers", "coverage", "profile build"): the preset of that row for this OS in the section "Presets by purpose" of the rules file (such a request is enough where the table below says "only by explicit name"); an app whose file lacks the section takes the row from the engine's file (`<engine>/.claude/rules/build-project.md`). A row that says `none` for this OS: say so and stop.
   - Otherwise by host (`uname -s`): Darwin -> `macos-<type>`. Windows (`MINGW*`, `MSYS*`, `CYGWIN*`, or PowerShell) -> `windows-clang-<type>`. The MSVC presets (`windows-msvc-*`) are fallbacks, taken only by explicit name: MSVC's debug information (`/Zi`, one `mspdbsrv` for every build on the machine, a PCH shared by all modules) breaks parallel builds now and then with `LNK1103` / `LNK4020 ... pdb is corrupted` / `C1090`, and a second run passes; clang has no `cl` PDB and no `mspdbsrv`.
   - Check it against `cmake --list-presets=build`. If it is missing (for example on Linux, where no presets exist yet), stop and show the list. Do not invent a preset or fall back to `cmake -B build`.
   - **The Windows presets run from any shell**, with no Visual Studio environment: their toolchain file finds the MSVC libraries and the Windows SDK (`<engine>/cmake/CLAUDE.md`, "The Windows toolchain"). A build folder from before it needs `cmake --preset <p> --fresh` once (`CMAKE_AR-NOTFOUND` or `No CMAKE_RC_COMPILER could be found` is the sign).

2. **Decide whether to configure** (`cmake --preset <p>`). Pass `--configure` to the build command of step 3 if any of these holds, or when unsure (without it the wrapper configures by itself only when `build/<p>/CMakeCache.txt` is missing):
   - `build/<p>/CMakeCache.txt` does not exist, or the `configure` argument was given.
   - `git status --porcelain -- <source paths>` shows added, deleted, renamed or untracked (`??`) files. Sources are collected with `GLOB_RECURSE` and no `CONFIGURE_DEPENDS`. The source paths are a field of the rules file.
   - `CMakePresets.json`, `CMakeUserPresets.json` or any `*.cmake` changed. Edits to `CMakeLists.txt` are picked up by Ninja itself.
   - A changed or new file under the source paths contains `BE_CLASS`, `BE_EVENT` or `BE_REFLECT_FIELD` (`git diff --name-only HEAD -- <source paths>`, plus untracked files, then `grep -l`). **Reflection code is generated only at configure time** (`add_reflection_target` / `be_add_app_reflection` -> `execute_process`), into `build/<p>/Generated/`. A plain build leaves stale `*.gen.hpp`.
   - Any case the rules file lists under "Extra configure triggers".

3. **Build:** `python3 <engine>/tools/runlog/runlog.py build --preset <p> [--configure] [--clean-first] [--target <tests>] [--verbose]` (`--clean-first` for `clean`; `--target <tests>` for `tests`; `--verbose` to see compiler commands). It runs `cmake --preset <p>` when asked or needed, then `cmake --build --preset <p>`, prints their output, exits with their code and queues a record of the run for the todo store (`<engine>/tools/runlog/CLAUDE.md`; with no store settings nothing is recorded, and a failure of the record never changes the exit code). When `<engine>/tools/runlog/runlog.py` does not exist (an app on an older engine), run `cmake --preset <p>` (when step 2 says so) and `cmake --build --preset <p>` with the same flags as before. Ninja already uses all cores. The field "Default build" of the rules file says what the preset builds without `--target`.
   - A first build in a new `build/<p>/` is full (SDL, SDL_image, ImGui, ...) and takes minutes. Run it in the background with output redirected to a log file in the scratchpad and wait for the completion notification. Do not poll, and do not set a timeout that would cut the build off.

4. **On failure,** read the log and report the first real errors:
   `grep -E "error:|FAILED:|CMake Error|ld: " <log> | head -20`.
   - Say which phase failed: configure (`Meta-generator failed`, `glslc not found`, missing submodule or Python package), compile, or link. The rules file has the "Extra failure hints" of the repository; give the matching fix.
   - Show each error as `path/to/File.cpp:line` with a line or two of context.
   - Fix code only when the user asked to "build and fix". Then rebuild, at most 3 iterations, and report what is left. Warnings: report only a count unless asked.

5. **Report.** Claim success only when the exit code is 0. State the preset, whether it was configure + build or build only, and the path of `<product>`. Say plainly if a step was skipped or failed.

## Output location and gotchas

- Executables: `build/<preset>/bin/<product>[.exe]`, the test executables beside it, static libraries in `build/<preset>/lib` (the engine's `cmake/BagiEngine.cmake` takes the output directory from the binary dir of the preset). Debug, Release and every other preset therefore sit side by side; nothing is deleted when switching. Flipping `BE_WITH_EDITOR` inside one preset still needs the rebuild described in the rules file, "Gotchas".
- Do not use `cmake -B build ...` (the old flat `build/` directory) and do not edit anything under `build/`.
- Release presets turn `ENGINE_ENABLE_ASSERTS` and `ENGINE_ENABLE_EXPECTS` off; Debug keeps them on.
- Exceptions are disabled (`ENGINE_NO_EXCEPTIONS`). C++23 is required.
- Do not run the app after a build unless asked. It opens a window. To launch it, use the `run` skill. The gtest executables open no window, but still run them only when asked (what `ctest` runs here: "Tests" in the rules file).
- After building C++ changes, remind the user about the `clang-format` and `strip-pch-includes` skills. Do not run them unasked.
- Everything else that holds only in one repository (extra gotchas, per-machine presets in `CMakeUserPresets.json`, the editor setup) is in the rules file.
