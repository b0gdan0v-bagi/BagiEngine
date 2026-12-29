# cmake/ — the engine setup and the build options

`BagiEngine.cmake` is the engine setup and the `be_*` functions apps build on; `BagiPlatformOptions.cmake` the platform options; `BagiWeb.cmake` the Emscripten side. A change to any `*.cmake` needs a configure. The option table and the rules for preset files: `.claude/rules/cmake-rules.md`.

## Presets

| OS | Presets |
|----|---------|
| macOS | `macos-debug`, `macos-release` (Clang + Ninja), `macos-release-editor`; `macos-profile` (profiler and allocation tracking, no editor), `macos-profile-tracy`, `macos-profile-editor`, `macos-release-stats` (`src/Modules/BECore/Profiler/HowToProfile.md`); `macos-rmlui-debug` / `-release`; `macos-debug-single-thread` ("Web-like build on the desktop"); `macos-asan`, `macos-tsan`, `macos-coverage`, `macos-time-trace` and `macos-fuzz`, `macos-fuzz-shipped` (the sections below) |
| Windows | `windows-clang-{debug,release}` (default), `windows-clang-profile-editor`, `windows-clang-release-stats`, `windows-clang-asan`, `windows-clang-debug-single-thread`; `windows-msvc-{debug,release,release-editor}` are fallbacks (their PDBs break parallel builds now and then: `LNK1103`, `C1090`) |
| Linux | `linux-server-release`, only for the room server, built in the Docker image of `tools/rooms/Dockerfile` with Postgres (`tools/rooms/README.md`); no app or test is built or checked on Linux. It keeps `CMAKE_POSITION_INDEPENDENT_CODE=OFF`: SDL_image would turn it ON, and the executables then fail against the PCH of the libraries ("is pie differs") |
| Android | `android-debug`, `android-release`, `android-release-stats` (no editor), `android-editor` (`android-release` with the editor); no tests; the APK takes the shaders of a desktop cook: `mobile/CLAUDE.md` |
| Web | `web-release`, `web-debug` (threaded: the page needs cross-origin isolation, which `tools/web/serve.py` and the Docker image send), their `-single-thread` and `-stats` variants, `web-editor` (the only one with the editor). Build only, no tests. The toolchain file finds the Emscripten SDK that `CI/scripts/setup_emsdk.py` installs once per machine; without it configure stops and names that command. The browser side: `tools/web/CLAUDE.md` |

Per-machine settings go in `CMakeUserPresets.json` (git-ignored). Without presets: `cmake -B build -G Ninja -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++`.

**Output goes under the binary dir of the build**: executables and shared libraries in `build/<preset>/bin`, static libraries in `build/<preset>/lib`, so presets sit side by side and nothing needs deleting when you switch. An app gets the same below its own `build/`. Switching `BE_WITH_EDITOR` inside one preset still needs the rebuild of "The editor option".

`BagiMigrate` (`tools/migrate/`) is added by `BagiEngine.cmake` after the modules, so an app has it too; it is in every default build but the web's and Android's.

## The Windows toolchain

The Windows presets take `toolchains/windows.cmake`: it names the MSVC libraries and the newest Windows SDK to the compiler and the binary tools, so no IDE or developer prompt is needed; LLVM and Ninja come from `PATH`. `ENGINE_VC_TOOLS_DIR`, `ENGINE_WINDOWS_SDK_DIR` and `ENGINE_WINDOWS_SDK_VERSION` (`-D` or environment) name others. Configure says when a folder needs `--fresh` (another toolset).

## The editor option

`BE_WITH_EDITOR` decides whether the editor panels of `src/Widgets/` and their tests are built (ImGui and `ImGuiWidget` are in every build):

- `AUTO` (default): ON except in a single-config Release, `RelWithDebInfo` or `MinSizeRel`. A multi-config generator picks sources at configure time, so `AUTO` is ON there.
- `ON`: also in Release. `OFF`: none; **a Debug build ignores `OFF`** with a configure warning.
- **A web or mobile build is the exception:** it has the editor only with `ON` (presets `web-editor`, `android-editor`), also in Debug, so a page or an APK never carries it by accident. On Android `src/main.cpp` adds `--editor`, over the `mode="Play"` of the mobile overlay.
- The definition `BE_WITH_EDITOR=1|0` is on every target (`kEditorBuilt` in `BECore/Application/RunMode.h`); code that needs an editor header is guarded with `#if BE_WITH_EDITOR`.
- What the run modes do with and without it: `src/Modules/BECore/CLAUDE.md`, "Run mode".

## The control server

`ENGINE_WITH_REMOTE_CONTROL` only decides whether the sockets are built (rooms need them too). Whether a build *serves* the control API (`--control`, `--mcp`, a config's `control`, `StartControlServerRequestEvent`) is the app's declaration: `be_add_app_executable(... CONTROL_SERVER)` writes `BagiAppTraits::kControlServer` into the generated `<Name>ContentRoots.cpp` (true when declared, and in a Debug build or with a multi-config generator whatever the app said), `src/main.cpp` hands `kEditorBuilt || kControlServer` to `Application::SetControlServerAllowed`, and a build that is not allowed ends the start with `Control API: not available in this build`. A tool (`BagiStress`, `BagiPlayer`) declares it; a game (`BagiDemo`) does not, so its release build has no API to attack. An app that `/perf`, `/qa` or a scenario replay measures in a release build declares it. The target property `BAGI_CONTROL_SERVER` holds the declaration for `be_target_serves_control`.

## The telemetry receiver

Every app executable has the cache variables `BAGI_TELEMETRY_URL_<App>` and `BAGI_TELEMETRY_KEY_<App>`, empty by default, taken from the environment variable of the same name by the configure that first makes them (later: `-D`). `be_link_telemetry_receiver` writes them into a generated source (`BagiTelemetry::kUrl` / `kKey`, read by `src/main.cpp`), so a build without them sends nothing. A desktop build with an address keeps its symbols after every link (`BagiTelemetrySymbols.cmake`; `tools/telemetry/CLAUDE.md`, "Symbols"), and under MSVC links with a `.pdb` for that. A web build gets no key. A value with a quote, a backslash, a blank or a character that is not printable ASCII stops the configure. Neither value belongs in a committed preset. What the engine does with them: `src/Modules/BECore/Telemetry/CLAUDE.md`, "Transports".

## The version and the icon of an app

`be_add_app_executable(... VERSION x.y.z)` (anything else is a `FATAL_ERROR`; default the engine version, read from `BECore/Utils/EngineVersion.h`, which is a configure dependency) is written to the export manifest (`version`) and to `<Name>.rc` (`BagiWindowsResource.cmake`): a VERSIONINFO and the icon `<app root>/windows/AppIcon.ico`, else the engine's `tools/export/windows/AppIcon.ico`. The `.rc` is a source of the executable itself, because the linker drops a resource object of a static library; `enable_language(RC)` is called in that file's directory scope (not allowed in a function), the toolchain file only names `rc.exe`. A Windows build only; the web and Android have no resource.

An app that keeps a changelog of its own (`tools/changelog/CLAUDE.md`, "An app's changelog") takes the version from `<app root>/changelog/version.txt` instead (`be_app_changelog_version`, `BagiAppChangelog.cmake`; a configure dependency), so an explicit `VERSION` beside it is a `FATAL_ERROR`, and gets the ctest `<Name>ChangelogCheck`.

## Web-like build on the desktop

The platform options are in `BagiPlatformOptions.cmake`; Emscripten forces Vulkan, SDL GPU, remote control and static SDL to the web values, but not `ENGINE_SINGLE_THREAD` (the web default is the threaded page). The presets `macos-debug-single-thread` and `windows-clang-debug-single-thread` run the task system of the single-thread page on the desktop, with tests and without emsdk: `ENGINE_SINGLE_THREAD=ON` and no Vulkan, so no SDL GPU. The editor and the control API are built, unlike on the web, but the control server cannot start without a thread, and their test set is not green (`.claude/rules/build-project.md`, "Tests").

## Compile-time measurement

`ENGINE_TIME_TRACE` (`BagiTimeTrace.cmake`) adds `-ftime-trace` to every compile (Clang only). The preset `macos-time-trace` turns ccache off, because a cache hit writes no trace. `CI/scripts/time_trace_report.py --build build/macos-time-trace` reads the traces. Headers are listed by **inclusive** parse time, so the rows overlap and are not added up.

**Protocol of a measurement:** two clean builds (delete the build folder) of `BagiEngineTests StressTests`, the machine's load written down. The figure that counts is the CPU total; wall time never decides, the clock moves with the load. The noise N is the difference of two clean builds of one tree. A compile-time change is kept only if the CPU total falls by at least `max(1 % of the base, 2 x N)`.

- Most of the compile time is template instantiation, not header parsing. Clang redoes in every TU the instantiations left pending at the end of a PCH unless it is built with `-fpch-instantiate-templates`, which CMake does not add for AppleClang: `BagiEngine.cmake` turns it on.
- The test targets share a PCH with gtest, `BagiTestPch`; the fuzz targets keep `BECore`'s (no gtest).

## Sanitizers and fuzzing

The commands, test preset settings and limits: `.claude/rules/build-project.md`, "Sanitizers", "Thread sanitizer" and "Fuzzing". All of it is in `BagiFuzz.cmake`.

- `ENGINE_SANITIZE`, a list of `address`, `undefined` and `thread`, covers every target, vendored code included. `thread` excludes `address` (so also `ENGINE_FUZZ`) and has no Windows runtime. The compiler guard tests the compiler id, because `MSVC` is also true for clang with the MSVC target.
- `undefined` includes `float-cast-overflow` and does not recover, so a finding stops the process and fails its test.
- `ENGINE_FUZZ` is `address;undefined`; `ENGINE_FUZZ_LIBFUZZER` adds libFuzzer and `be_add_fuzz_executable` (`tests/Fuzz/CLAUDE.md`).
- `macos-asan` is the ordinary Debug toolchain with asserts and expects ON. `macos-tsan` is `RelWithDebInfo`, so that the tests end in time. TSan does not model `std::atomic_thread_fence`: read a report on a seqlock with that in mind.
- **Suppressions of UBSan are compile-time** (`sanitizers/ignorelist.txt`, Clang only: GCC gets none), because its run-time `suppressions=` does not apply to a build that does not recover. **ASan:** a check in compiled code is silenced the same way; a report of a run-time interceptor out of a library that cannot be rebuilt goes into `sanitizers/asan.supp`. **TSan's are run-time** (`sanitizers/tsan.supp`): a report fails the process only at its end. All hold only what a vendored or system library owns and cannot pass, as their headers say; an engine finding is fixed. A change to the ignore list rebuilds everything; ccache does not hash that file by itself, so the two compiler launchers (`BagiCcacheLauncher.*`) put it into the key.
- `windows-clang-asan` is one static world (static release CRT, static SDL, no DLL): ASan's runtime for `/MD` fails every DLL link and the static one refuses a `/MD` object. With `address`, `be_link_engine` also reserves a larger main-thread stack on Windows and macOS (the comment there says why).
- An app that includes the engine's presets gets these; `${fileDir}` in a test preset is the engine's folder, which is how an app finds `asan.supp` and `tsan.supp`.
- Apple clang has no libFuzzer runtime, so `macos-fuzz` uses Homebrew LLVM; the compiler paths, sysroot and linker flags it needs are in its `fuzz` mixin (an Intel prefix goes into `CMakeUserPresets.json`). Never put Homebrew LLVM on `PATH` for `cmake --preset`.
- Asserts and expects stay ON in `macos-fuzz`: an assertion an input reaches is a finding. `macos-fuzz-shipped` turns them OFF in Release, so the code after a compiled-out `ASSERT` meets the bad input.

## Coverage

`ENGINE_COVERAGE` (`BagiFuzz.cmake`, independent of the sanitizers; Clang only, not on the web) compiles every target with source-based coverage. The profile path is baked into the binaries, so any run that exits, by ctest or by hand, leaves a profile with no environment variable. `macos-coverage` turns ccache off: an object cached from another checkout would map the coverage to that checkout's sources. The report: `CI/scripts/coverage_report.py` (`.claude/rules/build-project.md`, "Coverage").
