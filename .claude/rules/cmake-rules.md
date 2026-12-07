---
paths:
  - "**/CMakeLists.txt"
  - "**/*.cmake"
  - "CMakePresets.json"
---

# CMake Guidelines for BagiEngine

## Project Settings

- CMake 3.31+
- C++23 standard
- Ninja generator (recommended)

## External Dependencies

### Vendored Libraries (in `src/Modules/`)

These are included directly via `add_subdirectory()`:

| Library | Path | Purpose |
|---------|------|---------|
| EABase/EASTL | `src/Modules/EABase/` | EA's STL containers |
| pugixml | `src/Modules/pugixml/` | XML parsing |
| ImGui | `src/Modules/imgui/` | Immediate mode GUI |
| Box2D | `src/Modules/box2d/` | Box2D 3.2.0, 2D physics (MIT): static target `box2d`, built only for a target that links it (`EXCLUDE_FROM_ALL`). The wrapper `CMakeLists.txt` pins its options and builds the unedited upstream tree `box2d/` through upstream's own CMake file, which carries the determinism and SIMD flags. Version, files taken and update: its `README.md` |
| fmt | `src/Modules/fmt/` | Formatting library |
| stb | `src/Modules/stb/` | `stb_truetype.h` for glyph metrics and rasterization (INTERFACE target `stb`; the implementation is compiled only in `BECore/Text/Font.cpp`; trusted font files only) |
| RmlUi | `src/Modules/RmlUi/` | RmlUi 6.3 core (MIT), the third candidate for authoring UI screens. STATIC target `rmlui_core` (alias `RmlUi::Core`), added only when `ENGINE_UI_RMLUI=ON` and after the `ENGINE_NO_EXCEPTIONS` block (like GoogleTest). Its CMake file replaces the upstream ones; `RMLUI_FONT_ENGINE` is `none` by default (the host installs `RmlUiFontEngine` over the engine's `Font`, so no FreeType is needed) or `freetype` (RmlUi's own engine, needs FreeType installed; the host does not use it). The module `RmlUiHost` (`src/Modules/RmlUiHost/`) is its host |
| Tracy client | `src/Modules/tracy/` | Tracy Profiler v0.15.0 client (BSD-3), only with `ENGINE_PROFILER_TRACY=ON`: `public/TracyClient.cpp` is a source of `BECoreModule` (no target of its own) compiled with the Tracy definitions and without the PCH, like the one file that includes it, `Profiler/Backends/TracyProfilerBackend.cpp` (filtered out of the glob otherwise). Version and viewer: its `README.md` |

### Git Submodules (in `external/`)

| Library | Path | Type |
|---------|------|------|
| SDL3 | `external/SDL/` | Shared library |
| SDL_image | `external/SDL_image/` | Image loading dependency for texture pipeline |
| Vulkan-Headers | `external/Vulkan-Headers/` | Include-only, provides the `Vulkan::Headers` target |
| GoogleTest | `external/googletest/` | Test framework for `BagiEngineTests` (pinned to `v1.17.0`) |

`external/emsdk/` is the one submodule that is not a library: the installer of the Emscripten SDK for the `web-*` presets (pinned to tag `4.0.23`, which is the SDK version). Nothing links against it; the compiler lands in `external/emsdk/upstream/` when `python CI/scripts/setup_emsdk.py` runs (about 2 GB, once per checkout, on demand; `--check` tells whether it is installed). emsdk's own `.gitignore` keeps the installed SDK out of `git status`. Change the pin in the script's `EMSDK_VERSION` and in the submodule tag together.

`external/Vulkan-Loader/` is not a submodule: it is tracked in the repository and holds the prebuilt Windows loader (`vulkan-1.lib`); `VULKAN_SDK`, when set and containing `Lib/vulkan-1.lib`, is used for linking instead.

## Entry Points

- **`cmake/BagiEngine.cmake`** is the engine's entry point: dependencies, options, compiler/platform/output setup, the reflection functions, the engine modules and the public `be_*` functions. A top-level project `include()`s it right after `project()`. It is `include()`d, not `add_subdirectory()`'d, so `add_compile_definitions` / `-fno-exceptions` / output dirs also apply to the games. Every engine path in it goes through `BAGI_ENGINE_DIR` (the engine checkout), never `CMAKE_SOURCE_DIR`, because a game that carries the engine as a submodule is the top-level project.
- **`cmake/BagiPlatformOptions.cmake`**: `include()`d once by `BagiEngine.cmake` (after the C++ standard block, before SDL): the options `ENGINE_WITH_VULKAN`, `ENGINE_WITH_SDL_GPU`, `ENGINE_WITH_REMOTE_CONTROL`, `ENGINE_STATIC_SDL`, `ENGINE_SINGLE_THREAD`, the variable `ENGINE_TARGET_WEB` and the definitions `BE_WITH_REMOTE_CONTROL`, `BE_SINGLE_THREAD`, `PLATFORM_WEB`; on the web a threaded build (the default) also adds `-pthread` to `CMAKE_C_FLAGS`, `CMAKE_CXX_FLAGS` and `CMAKE_EXE_LINKER_FLAGS` before the first `add_subdirectory` (every object of the link needs it, the vendored SDL, SDL_image and EASTL included, or wasm-ld rejects the mix) and the definition `BE_WEB_THREAD_POOL_SIZE`; on the web also the definitions that make the vendored EABase / EASTL work without an edit: `EA_PLATFORM_SAMSUNG_TV` (EABase has no Emscripten branch and this is its one branch that takes the platform from a definition: Linux, POSIX, little endian, ARM32, whose EASTL atomics are mostly the compiler builtins wasm32 has; but `eastl::cpu_pause()` is `asm("yield")` and the barrier of `eastl::atomic` is `asm("dmb ish")`, which wasm cannot assemble: the engine uses `std::atomic` only) and `EASTL_DEBUG_BREAK_OVERRIDE=__builtin_trap` (the ARM debug break is inline assembly). Platform logic of the web build goes here and into `cmake/BagiWeb.cmake`, not into `BagiEngine.cmake`.
- **`cmake/BagiCompilerCache.cmake`**: `include()`d by `BagiEngine.cmake` right after the platform options, before the first target: ccache as `CMAKE_C_COMPILER_LAUNCHER` / `CMAKE_CXX_COMPILER_LAUNCHER` (Clang on macOS and Linux goes through `cmake/BagiCcacheLauncher.sh`, on Windows through `cmake/BagiCcacheLauncher.py` (a found Python; none that runs: no ccache), one rule in both: the PCH sloppiness, and a PCH is compiled without ccache and gets a constant `<pch>.sum`, which ccache hashes instead of the PCH, because the PCH of two checkouts is never byte-equal; `-Xclang -fno-pch-timestamp` so a rebuilt PCH is byte-equal in one checkout). Sharing between checkouts needs three things the file's header comment explains: that launcher, a PCH header given as `<BECore/pch.h>` (a path in `cmake_pch.hxx` is per checkout) and no PCH for the vendored SDL. A game's own `target_precompile_headers` should name its header the same way. Options in the table below.
- **`cmake/BagiWeb.cmake`**: `include()`d by `BagiEngine.cmake` before the platform options (they read `BE_WEB_THREAD_POOL_SIZE` from it); functions only (plus the Release flags on Emscripten: `-O2 -DNDEBUG`, the level is the cache variable `BE_WEB_OPTIMIZATION`), no dependence on the rest of the setup, so `tools/web/tests/check_bagi_web.cmake` includes it alone under `cmake -P`. `be_web_preload_args` (the `--preload-file` entries of the `config/` and `assets/` folders of the engine, game and web layers and of the `config/` of the game's `web/` on top (`GAME_WEB_ROOT`), virtual roots `/bagi/engine`, `/bagi/game`, `/bagi/web`, `/bagi/game-web`), with `COOKED_DIR` the `layer<k>/config` of a desktop cook in place of the engine's and the game's `config/` (the cache variable `ENGINE_WEB_COOKED_DIR`, empty: XML; a missing layer stops the configure and names `<Name>Cook`), `be_web_link_options` (the `-s` settings, `--shell-file web/shell.html`; `-sASSERTIONS=1` in Debug only, as a `$<CONFIG:Debug>` generator expression; without `SINGLE_THREAD` also `-pthread`, `-sPTHREAD_POOL_SIZE=<BE_WEB_THREAD_POOL_SIZE>` (5: the `TaskManager`'s `kMaxWorkerThreads` plus one, the Web Workers created before `main()`), `-sPTHREAD_POOL_SIZE_STRICT=2` and `-sMAXIMUM_MEMORY=<BE_WEB_MAXIMUM_MEMORY>` (2 GB, which shared memory with growth needs fixed); no `PROXY_TO_PTHREAD`; `TaskSystem/CLAUDE.md`, "Browser"), `be_web_generate_shell` (a copy of `web/shell.html` in the target's binary dir with `@BAGI_WEB_THREADS@` set to `1` or `0`, so the shell of a threaded page can refuse to start without cross-origin isolation; the link options take it as `SHELL_FILE`), `be_web_parse_preload_spec` (a preload entry back into its folder and virtual path), `be_web_configure_target` (suffix `.html`, the options, the preload package, the content files and a stamp with their list (`be_web_content_inputs`) as `LINK_DEPENDS` so an edit, an added or a deleted file under `config/` or `assets/` relinks the `.data` package, a game's `web/config/` that is not there yet included, and the `BAGI_*_ROOT` definitions as those virtual paths; `be_add_game_executable` calls it on the web instead of baking the checkout paths). It also gives the toolchain's `WHOLE_ARCHIVE` link feature the attributes the desktop ones have (`OVERRIDE=DEFAULT`; the toolchain file defines none, and without them CMake refuses a module that an executable links whole and a game module links plainly). The link settings were checked against `settings.js` of emsdk 4.0.23 and a game executable links with them (the defaults that are right already, `GL_ENABLE_GET_PROC_ADDRESS` on and `ASSERTIONS` off from `-O1`, are not repeated); `-O2` is on every compile and link line of `web-release`; the content package and a source path with a space or an `@` (written `@@` in the spec, as emcc's file packager reads it) were built for real. `SDLIMAGE_TIF` and `SDLIMAGE_WEBP` are forced OFF on the web (`BagiEngine.cmake`, in front of the SDL_image `add_subdirectory`: the vendored libtiff and libwebp were 444 KB of `.wasm` and nothing ships those formats); PNG, JPEG, GIF, QOI and XPM stay. The whole build was run in a real browser (headless Chromium and Edge, `tools/web/tests/CLAUDE.md`): the `-sEXIT_RUNTIME=1` / `emscripten_cancel_main_loop()` / `Finish()` path of `src/main.cpp` works (the Quit button ends the runtime, `Module.onExit` is called with no status, the canvas stays blank and the shell says so). Every web preset writes to its own `build/<preset>/` (the page into `bin/`), so the threaded and the single-thread configurations, whose libraries are built with and without `-pthread`, never meet.
- **`cmake/BagiAndroid.cmake`**: `include()`d by `BagiEngine.cmake` after the export; `be_android_configure_target`, which `be_add_game_executable` calls on Android (where the game is a `SHARED` library `lib<Name>.so`, with no content roots, cook target or export manifest): links `android` and `log` and writes `<binary dir>/android/<Name>.json` for `tools/mobile/android_apk.py`. `cmake/android/BagiAndroidToolchain.cmake` is the toolchain file of the `android-*` presets: it finds the NDK and includes the NDK's own (`mobile/CLAUDE.md`).
- **`cmake/BagiShaders.cmake`**: `include()`d by `BagiEngine.cmake` in front of the GPU backend modules; the shared shader steps ("Shaders").
- **`cmake/BagiExport.cmake`**: `include()`d by `BagiEngine.cmake` next to the notices; `be_add_export_manifest`, which `be_add_game_executable` calls, writes `<binary dir>/export/<Name>.json` for `tools/export/` (none with a multi-config generator); on the web it holds the target and the content roots only. A runtime library a game executable gets beside it goes into the manifest too, or an exported package starts without it (`tools/export/CLAUDE.md`).
- **`cmake/BagiNotices.cmake`**: `include()`d by `BagiEngine.cmake` after the platform options (`ENGINE_TARGET_WEB`); functions and `BE_NOTICES_PLATFORM_ARGS` (`--platform web` on a web build, for the build of a file and its verify), no dependence on the rest of the setup, so `CI/scripts/tests/test_notices_cmake.py` includes it alone into a throwaway project (a plain target, a `MACOSX_BUNDLE` target on macOS, the web case by `-DENGINE_TARGET_WEB=TRUE`).
- **Root `CMakeLists.txt`** (this repository): `project(BagiEngine)`, `include(cmake/BagiEngine.cmake)`, `add_subdirectory(tests)`, `add_subdirectory(tools/stress)`, `add_subdirectory(tools/demo)`; no game lives in this repository.
- **The `CMakeLists.txt` of a game** (its own repository): the root of the game (standalone block at the top: `if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)` -> `project()` + `include(engine/cmake/BagiEngine.cmake)`).

### Dependency Loading Order in `cmake/BagiEngine.cmake`

```cmake
# 1. Vendored EA Libraries
add_subdirectory(${BAGI_ENGINE_DIR}/src/Modules/EABase)

# 2. SDL3 (git submodule), then SDL_image, then Vulkan-Headers
# 3. Other vendored libraries: pugixml, imgui, fmt, stb, dr_libs, box2d
# 4. GoogleTest (if ENGINE_BUILD_TESTS) -- after the ENGINE_NO_EXCEPTIONS block, see below
# 5. Reflection functions (add_reflection_target, be_add_game_reflection)
# 6. Engine modules (BECore first!)
add_subdirectory(${BAGI_ENGINE_DIR}/src/Modules/BECore)
add_subdirectory(${BAGI_ENGINE_DIR}/src/Modules/Events)
add_subdirectory(${BAGI_ENGINE_DIR}/src/Modules/TaskSystem)
add_subdirectory(${BAGI_ENGINE_DIR}/src/Modules/Physics)
add_subdirectory(${BAGI_ENGINE_DIR}/src/Modules/RemoteControl)
add_subdirectory(${BAGI_ENGINE_DIR}/src/Modules/SDL)
add_subdirectory(${BAGI_ENGINE_DIR}/src/Modules/Vulkan)
add_subdirectory(${BAGI_ENGINE_DIR}/src/Modules/SdlGpu)   # if(ENGINE_WITH_SDL_GPU)
add_subdirectory(${BAGI_ENGINE_DIR}/src/Modules/Games)
add_subdirectory(${BAGI_ENGINE_DIR}/src/Modules/Rooms)
add_subdirectory(${BAGI_ENGINE_DIR}/src/Modules/RoomClient)   # unconditional: the web build has it
if(ENGINE_WITH_REMOTE_CONTROL)
    add_subdirectory(${BAGI_ENGINE_DIR}/src/Modules/RoomStore)
    add_subdirectory(${BAGI_ENGINE_DIR}/src/Modules/RoomServer)
endif()
add_subdirectory(${BAGI_ENGINE_DIR}/src)          # RuntimeModule: src/Application + src/Widgets
# 7. Test support (BagiEngineTestSupport), if ENGINE_BUILD_TESTS
```

The vendored `src/Modules/imgui/CMakeLists.txt` uses `${CMAKE_SOURCE_DIR}/external/SDL/include`; `BagiEngine.cmake` adds the right path with `target_include_directories(imgui ...)` instead of editing vendored code.

## Public API (`cmake/BagiEngine.cmake`)

| Function | Purpose |
|----------|---------|
| `be_add_module(<Name> [LINK libs...])` | STATIC `<Name>Module` from `<dir>/src/**`: PCH reuse + force-include, `IMGUI_VULKAN_AVAILABLE=1`, `REFLECTION_GENERATED=1`, include roots (engine `src`, `src/Modules`, own `src`, build dir: what `<...>` includes are resolved against, so a module's header is `<Module/Foo.h>`). Used by `Games` and the games |
| `be_add_game_reflection(<Target> [SOURCE_DIRS ..] [INCLUDE_DIRS ..])` | Runs the generator for a game module (defaults: `<dir>/src`); the engine's reflected headers are only parsed as reference. See `reflection-module.md` |
| `be_add_game_executable(<Name> [GAME_ROOT dir] [NOTICES file] [SOURCES ..] [MODULES ..])` | Executable from the engine's `src/main.cpp`: `WHOLE_ARCHIVE` engine runtime and game modules, the content roots in a generated source of a tiny `<Name>ContentRoots` library (`be_link_content_roots`: `BagiContentRoots::kEngine` / `kGame`, the only source that names the checkout path, so objects are shared between checkouts; not `-D` defines), DLL/dylib copy, rpath, natvis; on the desktop also the custom target `<Name>Cook` (not in `ALL`): `<exe> --cook=build/<preset>/cooked/<Name> --cook-verify`, the content cooked by the executable that ships it (`src/Modules/BECore/Cook/`). On the web (`ENGINE_TARGET_WEB`) it calls `be_web_configure_target` instead: an HTML page whose roots are virtual paths in the preloaded package, `BAGI_WEB_ROOT` (the `web/` overlay) added, and no DLL copy. Every executable gets the third-party notices file (`be_add_third_party_notices`: the engine's `THIRD_PARTY_NOTICES.md` plus the game's own `NOTICES`, default `<GAME_ROOT>/THIRD_PARTY_NOTICES.md` when it exists) in three places: `THIRD_PARTY_NOTICES.txt` next to the executable, in `Contents/Resources` of a `MACOSX_BUNDLE` target, `<Name>.notices.txt` next to the page on the web; with `ENGINE_BUILD_TESTS` also ctest `<Name>ThirdPartyNotices` (`smoke`; `verify` of the built file, a skip when it is not built) |
| `be_add_third_party_notices(<target> [GAME_NOTICES file] [PER_TARGET])` | POST_BUILD step of `<target>`: `CI/scripts/third_party_notices_bundle.py build` writes the notices file (the places above; the tables and the script are `LINK_DEPENDS`, the script writes only on a change); a web build passes `--platform web`, so the rows marked `ships on the web` are in a page's file only. `PER_TARGET` (a program that shares its folder with other products): the file is `<target>.notices.txt` next to the executable. No Python: one warning, no file. `be_third_party_notices_file(<var> <target> [PER_TARGET])` gives the generator expression of its path; `be_game_notices_table(<var> <default folder> <file>)` the game's own table of a product (empty for none and for the engine's) |
| `be_add_headless_executable(<Name> SOURCES .. [LINK ..] [NOTICES file])` | A console program on the engine core: its own `main`, no window, no `Application`; the core `WHOLE_ARCHIVE`, `GamesModule`, `LINK` modules plainly. Its third-party notices are `<Name>.notices.txt` next to it (`PER_TARGET`; the game's own table: `NOTICES`, default `THIRD_PARTY_NOTICES.md` of the top-level source dir when it exists). For `BagiRoomServer` and `BagiRoomClientProbe` |
| `be_add_game_tests(<Name> SOURCES .. [LINK ..] [WHOLE_ARCHIVE ..] [SHARDS n] [PROPERTIES ..])` | gtest executable on `BagiEngineTestSupport`, registered as `SHARDS` (default `ENGINE_TEST_SHARDS`) ctest shards, each with the ctest `PROPERTIES` (not `ENVIRONMENT`, the shards own it) (or per case with `ENGINE_TESTS_PER_CASE`; only when `ENGINE_BUILD_TESTS`); the calling folder is an include root, so a helper `tests/Foo/Bar.h` of a `CMakeLists.txt` in `tests/` is `<Foo/Bar.h>`. `WHOLE_ARCHIVE` links modules whole, for a test that loads the game's own scene file: a component that no test names is otherwise dropped by the linker and the scene silently lacks it |
| `be_deploy_vulkan_loader(<target> [out_var])` | POST_BUILD copy of the Vulkan loader next to an executable that links `VulkanModule`, or that runs SDL's Vulkan driver (`BagiSdlGpuTests`); nothing without `ENGINE_WITH_VULKAN` (Windows: `VULKAN_SDK/Bin`, else the vendored folder, nothing when neither has the DLL; macOS: the vendored dylib; Linux: the system's); `be_add_game_executable` calls it |
| `be_add_game_control_tests(<ExeTarget> [SCRIPT file])` | ctest entry `<ExeTarget>ControlSmoke`: runs `tools/control/tests/smoke.py` (or `SCRIPT`) against the game executable, which it starts with `--control`; exit code 77 is a skip (executable not built). Call it from the game's CMakeLists, never from the engine's `tests/`. The script runs the game `--headless` (no window; `--window` for a real one), once per clock (only when `ENGINE_BUILD_TESTS`). The test environment has `BAGI_ENGINE_DIR`, so a game's `SCRIPT` (BagiEngine-Chess has one: `tests/control_smoke.py`) can import `smoke.py` and call its `run_smoke()` with its own scenarios |
| `be_add_game_cook_test(<ExeTarget>)` | ctest entry `<ExeTarget>CookVerify` (label `smoke`, no lock: no window, no port): `<exe> --cook=<folder of its own under the build dir> --cook-verify` through `cmake/BagiCookVerify.cmake`, so the game's `config/` is cooked and read back against its XML. A missing executable is a skip (`SKIP_REGULAR_EXPRESSION`; `cmake -P` cannot return 77). Call it from the game's CMakeLists, as the control tests (only when `ENGINE_BUILD_TESTS`) |
| `be_add_game_scenario_tests(<ExeTarget> DIR <folder> [INVARIANTS <module>])` | One ctest entry `<ExeTarget>Scenario.<file>` per `*.jsonl` file of `DIR` (relative to the calling CMakeLists, globbed with `CONFIGURE_DEPENDS`): `tools/control/bagi_play.py` plays the recorded control session against the game executable (77 skips when it is not built; no file registers nothing); a screenshot line with `reference` compares the picture with a PNG in the scenario's folder (`tools/control/CLAUDE.md`, "Playing a scenario"; the PNG is not a scenario file, so it registers nothing). Same lock and limits as the control smoke test. `INVARIANTS` (a Python module, relative to the calling CMakeLists; a missing file is a configure error) adds `<ExeTarget>QaReplay.<file>` per scenario: `tools/qa/bagi_qa.py replay` with the generic checks and the module's invariants, which also holds a fix whose scenario has no failing `expect` (a version that goes back, a game's invariant); the scenario header's flags must hold `--headless` and `--manual-clock`; without it nothing changes. A game in another repository calls it with its own folder (`tools/stress/tests/scenarios` is the engine's example: `BagiStressScenario.*`) |
| `be_link_engine(<target> [WITH_RUNTIME])` | `WHOLE_ARCHIVE` link of the engine core, `Physics` included (and, with `WITH_RUNTIME`, renderer backends (`SdlGpuModule` where it is built, so every game executable has it), `Games`, `Runtime`) |
| `be_force_include_pch(<target>)` | `/FIBECore/pch.h` (MSVC) or `-include "BECore/pch.h"` |

There is no `Math` CMake module: the math types live in `BECore/Math/` and are part of `BECoreModule`.

## Module Structure

Each engine module has its own `CMakeLists.txt`:
- Collect sources with `file(GLOB_RECURSE ...)`
- Create `STATIC` library (`be_add_module` does this for modules laid out as `<dir>/src/<Name>/`)
- Include directories: own `src/` + cross-module path
- Link to `BECoreModule` if needed
- Reuse PCH: `target_precompile_headers(MyModule REUSE_FROM BECoreModule)`. Targets whose sources rely on the PCH contents (game executables, `RuntimeModule`, game modules, test executables) also force-include it via `be_force_include_pch`. A gtest target reuses `BagiTestPch` instead (the same PCH with `<gtest/gtest.h>` after it; `tests/Common/CMakeLists.txt`)
- Reflected classes in an **engine** module: add its source directory to `source_dirs` / `scan_dirs` of `BECoreModule` in `CI/meta_generator/reflection_targets.json`. Only `BECoreModule` calls `add_reflection_target()`. **Game** modules call `be_add_game_reflection()` instead and have no entry in that file
- Registration code (factories) lives in static initializers, so executables link the engine libraries and the game modules with `WHOLE_ARCHIVE` (`be_link_engine`, `be_add_game_executable`)

## Build Options

| Option | Default | Effect |
|--------|---------|--------|
| `ENGINE_NO_EXCEPTIONS` | `ON` | `-fno-exceptions` / `/EHs-c-`, `ENGINE_NO_EXCEPTIONS=1`, `EASTL_EXCEPTIONS_ENABLED=0`, `FMT_EXCEPTIONS=0` (fmt would read `_HAS_EXCEPTIONS` of the MSVC library, 1 whatever the flags, and use `try` with Clang on Windows) |
| `ENGINE_ENABLE_ASSERTS` | `ON` | `ASSERT` / `FATALERROR`; compiled out when `OFF` |
| `ENGINE_ENABLE_EXPECTS` | `ON` | `EXPECT`; compiled out when `OFF` |
| `ENGINE_BUILD_TESTS` | `ON` | GoogleTest, `BagiEngineTestSupport`, `BagiEngineTests` and the game test executables |
| `ENGINE_TEST_SHARDS` | `16` | ctest entries per gtest executable (gtest shards; `.claude/rules/tests-module.md`, "Rules") |
| `ENGINE_TESTS_PER_CASE` | `OFF` | `ON`: one ctest entry and process per gtest case (`gtest_discover_tests`), instead of the shards |
| `ENGINE_UI_RMLUI` | `OFF` | Builds the vendored RmlUi (`rmlui_core`) and its host `RmlUiHostModule` (`be_add_module` + `be_add_game_reflection`, after `Games`); `be_link_engine` links the host `WHOLE_ARCHIVE` into every executable and test executable, and `tests/RmlUiHost/` joins `BagiEngineTests`. Presets: `macos-rmlui-debug` / `macos-rmlui-release`. |
| `ENGINE_WITH_VULKAN` | `ON` | `OFF`: `VulkanModule` is not added, linked or deployed (its loader DLL is not copied). The window config must then name the SDL renderer: a game whose `ApplicationConfig.xml` says `VulkanRendererBackend` does not start (`SDL3ApplicationFabric::Create` logs `renderer 'VulkanRendererBackend' is not available in this build` and fails); the web overlay `web/config/` sets `SDLRendererBackend`, and `--headless` always uses the SDL renderer. `Vulkan::Headers` stays (imgui needs it). Forced `OFF` on Emscripten |
| `ENGINE_WITH_SDL_GPU` | `ENGINE_WITH_VULKAN` | `SdlGpuModule` (`src/Modules/SdlGpu/`) and `BagiSdlGpuTests`; it needs `slangc`, so the default is the builds that need it already. `OFF`: neither is added and `BagiHeadersStandalone` leaves their headers out. Every game executable links the module (`be_link_engine WITH_RUNTIME`). Forced `OFF` on Emscripten and Android |
| `ENGINE_WITH_REMOTE_CONTROL` | `ON` | The sockets of the engine: the control API server, the WebSocket client and the room server. `OFF`: `RemoteControlModule` is not added and `Application` does not start the socket server (`--control` then logs `Control API: not available in this build` and the start fails); definition `BE_WITH_REMOTE_CONTROL=1\|0`. `RoomStoreModule` and `RoomServerModule` are not added either, and `RoomClient` is built without its desktop transport (`MakeDefaultRoomTransport()` is nullptr unless the build is the browser). `tests/CMakeLists.txt` still names `RemoteControlModule` and `RoomServerModule`, so a build with this `OFF` needs `-DENGINE_BUILD_TESTS=OFF`. Forced `OFF` on Emscripten |
| `ENGINE_WITH_POSTGRES` | `OFF` | `ON`: the Postgres backend of `RoomStore` over the system's libpq (`find_package(PostgreSQL REQUIRED)`, so configure fails without it; refused on Windows); definition `BE_ROOMSTORE_POSTGRES=1\|0`. `ON` in the preset `linux-server-release`; without `ENGINE_WITH_REMOTE_CONTROL` it does nothing |
| `ENGINE_STATIC_SDL` | `OFF` | `ON`: SDL3 and SDL3_image are static libraries; `SDL3-shared` stays as an INTERFACE shim over `SDL3::SDL3-static` (the vendored imgui file and our modules link that name); no SDL DLL is copied. `ON` forces the cache entry `BUILD_SHARED_LIBS` to `OFF` (SDL_image follows it) and `OFF` forces it back to `ON`, so one build folder can switch. Forced `ON` on Emscripten |
| `ENGINE_SINGLE_THREAD` | `OFF` | The definition `BE_SINGLE_THREAD=1\|0` (the task system without worker threads). Not forced on Emscripten: the web default is the threaded build (`-pthread`, a pool of Web Workers, SDL with `SDL_PTHREADS=ON`; the page needs cross-origin isolation); `ON` there is the single-thread page (presets `web-*-single-thread`, `SDL_PTHREADS=OFF`) |
| `ENGINE_PROFILER` | `OFF` | The definition `BE_PROFILER=1\|0`: the `BE_PROFILE_*` macros record (off: they compile to nothing and do not evaluate their arguments). The recorder, the Chrome-trace writer and the frame statistics compile in every build. On Emscripten it follows `ENGINE_PROFILER_STATS` (off without it). `src/Modules/BECore/Profiler/CLAUDE.md` |
| `ENGINE_PROFILER_ALLOC` | `OFF` | Needs `ENGINE_PROFILER` (configure stops otherwise). `BE_PROFILER_ALLOC=1\|0`; `ON` replaces every form of the global `operator new` / `delete` in `BECoreModule` to count allocations; it also defines `EASTL_NAME_ENABLED=1` and `EASTL_DEBUGPARAMS_LEVEL=1` for every target (EASTL's allocation names reach the tracker, and containers get a name member, so only with this option). Forced `OFF` on Emscripten |
| `ENGINE_PROFILER_TRACY` | `OFF` | Needs `ENGINE_PROFILER`. `BE_PROFILER_TRACY=1\|0`; `ON` builds the vendored Tracy client (`src/Modules/tracy/`) and the Tracy backend, which becomes the default backend. Forced `OFF` on Emscripten |
| `ENGINE_PROFILER_STATS` | `OFF` | The stats build: the definition `BE_PROFILER_STATS=1\|0`; `ON` forces `ENGINE_PROFILER` ON, also on Emscripten (the one way to have the profiler on the web), and counts nothing itself: the desktop presets `macos-release-stats` and `windows-clang-release-stats` add `ENGINE_PROFILER_ALLOC` (mixin `stats-alloc`), the web ones `web-release-stats` and `web-release-single-thread-stats` (mixin `stats`) keep it forced `OFF` until `AllocPlatform` is checked under wasm. Once forced, `ENGINE_PROFILER` stays ON in that build folder: switch it back with `-DENGINE_PROFILER=OFF` |
| `ENGINE_CCACHE` | `ON` | Compile through ccache when it is on the PATH (none: a plain build). Not for MSVC (cl.exe) or Emscripten; Clang on Windows is covered. `cmake/BagiCompilerCache.cmake` |
| `ENGINE_CCACHE_BASE_DIR` | `""` | ccache's `base_dir` (and `hash_dir=false`): checkouts under it share cache hits (the main checkout and the worker folders). Empty: the environment variable of the same name, then the `base_dir` of the ccache configuration (which wins when set). The compiler then sees paths relative to the build folder, so `__FILE__`, diagnostics and debug info are relative (the debug info of an object restored from another checkout names that checkout's folder as its compilation directory); none of the three keeps absolute paths and shares nothing between build folders |
| `ENGINE_COVERAGE` | `OFF` | Clang source-based coverage on every target, vendored code included (the report filters it out): each instrumented executable that exits writes a profile into `<binary dir>/profraw`. A configure error with another compiler and on the web. Preset `macos-coverage`; report `CI/scripts/coverage_report.py`. `cmake/BagiFuzz.cmake` |
| `BE_WITH_EDITOR` | `AUTO` | `AUTO` / `ON` / `OFF`; sets `BE_EDITOR_ENABLED` and the definition `BE_WITH_EDITOR=1\|0` on every target; when off, the editor panels and their tests stay out of `RuntimeModule` and the test executables (`src/CMakeLists.txt`, `tests/CMakeLists.txt`). `AUTO` is ON except in a single-config Release; Debug ignores `OFF` with a WARNING. Presets `macos-release-editor` / `windows-msvc-release-editor`. On Emscripten only `ON` gives the editor (preset `web-editor`); `AUTO` and `OFF` give none, also in Debug (one status line when `AUTO` would have). Libraries of the other setting stay in the preset's `lib/` when `-DBE_WITH_EDITOR` is switched inside one preset: delete every `lib/*.a` then. `cmake/CLAUDE.md`, "The editor option" |

## Module Dependencies Order

BECoreModule must be first (provides PCH):
1. `BECore` — first!
2. `Events`
3. `TaskSystem`
4. `Physics` (`be_add_module`, links `TaskSystemModule`, and `box2d` `PRIVATE`; `be_link_engine` links it `WHOLE_ARCHIVE`: nothing names the object that installs the Box2D hooks before `main`, nor the registration of the physics components)
5. `RemoteControl` (`be_add_module`; links `ws2_32` on Windows; has no static initializers, so it is linked plainly: `RuntimeModule` links it for the executables and `BagiEngineTests` takes it through `LINK RemoteControlModule`)
6. `SDL`
7. `Vulkan`, `SdlGpu` (`be_add_module`, only with `ENGINE_WITH_SDL_GPU`; links `SDLModule`; whole into game executables, which its `BE_CLASS` registrations need, and plainly into `BagiSdlGpuTests` through `LINK SdlGpuModule`), `Games`, `Rooms` (`be_add_module`, links `GamesModule`; pure code, no static initializers, so it is linked plainly: `BagiEngineTests` takes it through `LINK RoomsModule`), `RoomClient` (links `RoomsModule`, and `RemoteControlModule` with `ENGINE_WITH_REMOTE_CONTROL`, and on Emscripten the library `websocket.js` that the browser transport calls; built in every configuration, the web build included; linked plainly; `BagiEngineTests` takes it through `LINK RoomClientModule`; with `ENGINE_WITH_REMOTE_CONTROL` its `CMakeLists.txt` also builds the executable `BagiRoomClientProbe`, which the ctest entry `BagiRoomServerSmoke` runs), `RoomStore` (only with `ENGINE_WITH_REMOTE_CONTROL`; links `GamesModule` and `RoomsModule`, linked plainly; SQLite is the system's through `find_package(SQLite3 QUIET GLOBAL)`: the definition `BE_ROOMSTORE_SQLITE=1|0` and the cache entry `BE_ROOMSTORE_SQLITE_TARGET` that `tests/CMakeLists.txt` links; libpq with `ENGINE_WITH_POSTGRES`; its `CMakeLists.txt` builds the executable `BagiRoomStoreCheck`), `RoomServer` (only with `ENGINE_WITH_REMOTE_CONTROL`; links `RoomsModule`, `RoomStoreModule` and `RemoteControlModule`, also linked plainly; its `CMakeLists.txt` builds the executable `BagiRoomServer` and registers the ctest entry `BagiRoomServerSmoke`), `RmlUiHost` (only with `ENGINE_UI_RMLUI`), `Runtime` (`src/`); a game is built in its own repository, on top of the engine submodule

## Tests (GoogleTest)

- `ENGINE_BUILD_TESTS` (default `ON`) controls `enable_testing()`, `add_subdirectory(external/googletest)`, `BagiEngineTestSupport` and the test executables.
- GoogleTest is added **after** the `ENGINE_NO_EXCEPTIONS` block in `cmake/BagiEngine.cmake` on purpose, so it is compiled with the same `-fno-exceptions` as the test sources. `gtest_force_shared_crt` is `ON` (the engine uses `/MD`); `BUILD_GMOCK` and `INSTALL_GTEST` are `OFF`.
- Every test executable is created with `be_add_game_tests`: `BagiEngineTests` (`tests/CMakeLists.txt`), `BagiVulkanTests` (`tests/Vulkan/CMakeLists.txt`, with `ENGINE_WITH_VULKAN`; one shard), `BagiSdlGpuTests` (`tests/SdlGpu/CMakeLists.txt`, with `ENGINE_WITH_SDL_GPU`; one shard), `StressTests` (`tools/stress/CMakeLists.txt`) and `DemoTests` (`tools/demo/CMakeLists.txt`); a game's tests are in its repository. The function applies the `REUSE_FROM BagiTestPch` PCH (BECore's with gtest), force-include of `BECore/pch.h`, `IMGUI_VULKAN_AVAILABLE=1` + `REFLECTION_GENERATED=1`, `${CMAKE_BINARY_DIR}` on the include path for `<Generated/*.gen.hpp>`, and `WHOLE_ARCHIVE` for the engine core of `be_link_engine` so static-initializer registrations survive. `main()`, the engine environment and the assert bridge come from the static library `BagiEngineTestSupport` (`tests/Common/`).
- **Parallel run.** `test-base` in `CMakePresets.json` sets `execution.jobs` 8, so `ctest --preset <p>` runs eight entries at once (`-j1` switches it off; `CTEST_PARALLEL_LEVEL` does not override a preset). A gtest executable is `ENGINE_TEST_SHARDS` entries `<Name>.Shard<k>` (cache variable; gtest's `GTEST_TOTAL_SHARDS` / `GTEST_SHARD_INDEX` in each entry's environment, a `TIMEOUT`, label `unit`), each running its cases in one process, and carries no lock: the tests are written to run beside each other and after each other (`.claude/rules/tests-module.md`, "Rules"). `be_add_game_control_tests` and `be_add_game_scenario_tests` set `RESOURCE_LOCK bagi_control_smoke` (two games with the control API never run together; unit tests run beside them), `SKIP_RETURN_CODE 77` and `TIMEOUT 120`. It is not `RUN_SERIAL`, which would stop the whole run for the time of the test. A test of a game that cannot run beside others sets `RUN_SERIAL` or a `RESOURCE_LOCK` in `set_tests_properties` in its own CMakeLists.
- `ENGINE_TESTS_PER_CASE=ON` (option, OFF) registers one entry per case instead: `gtest_discover_tests(<Name> DISCOVERY_MODE PRE_TEST WORKING_DIRECTORY ${CMAKE_BINARY_DIR})`, the cases listed when `ctest` starts. Either way the tests run from the top build folder `build/<preset>` (the folder the compiler runs in: with a ccache `base_dir`, `__FILE__` is relative to it, and the tests that read the source tree through `__FILE__` need it as the working directory); without content roots `FileSystem` finds `config/` by walking up from it. The test environment pins the engine's `config/` / `assets/` through `BagiContentRoots::kEngine`. `WORKING_DIRECTORY` also decides where `cmake_test_discovery_*.json` is written: never a folder of the source tree. An out-of-tree build directory needs the executable started from inside the repository.
- Build them with `cmake --build --preset <preset> --target BagiEngineTests StressTests DemoTests` (`BagiEngineTests` depends on `BagiVulkanTests` and `BagiSdlGpuTests`): a plain `--build --preset <preset>` builds everything (`all`); the build presets name no targets, so that a game repository can include these presets (a preset name cannot be redefined by the including file).

## Best Practices

| Practice | Visibility |
|----------|------------|
| Headers other modules need | `PUBLIC` |
| Implementation details | `PRIVATE` |
| Static libraries | Always for engine modules |
| PCH reuse | `REUSE_FROM BECoreModule`; gtest targets `REUSE_FROM BagiTestPch` |

## Platform-Specific

- MSVC: `/FIBECore/pch.h` for force include; exceptions off with `/EHs-c-`
- Clang/GCC: `-include "BECore/pch.h"`; exceptions off with `-fno-exceptions`
- The project sets no `/W4` or `-Wall -Wextra` of its own for engine targets; `COMPILER_CLANG` / `COMPILER_GCC` / `COMPILER_MSVC` are defined globally

## Shaders

Each GPU backend module turns its shaders into code at build time and embeds it in headers of its build folder; no compiled shader is committed. `cmake/BagiShaders.cmake` (functions only, included before the backend modules) holds what they share: the `slangc` lookup, `be_compile_slang` (one entry point of a `.slang` file as SPIR-V or Metal source) and `be_embed_shader` (`cmake/SpvToHeader.cmake`, `cmake/TextToHeader.cmake`).

- `src/Modules/Vulkan/CMakeLists.txt` (target `VulkanShaders`): SPIR-V only. `compile_shader` takes a GLSL file of the module (`glslc`), `compile_slang_shader` one entry point of a `.slang` file of `BECore/Renderer/Render3D/Shaders/`, where a shader lives that more than one backend compiles.
- `src/Modules/SdlGpu/CMakeLists.txt` (target `SdlGpuShaders`): `compile_sdl_shader` gives SPIR-V in SDL's binding layout and, on Apple, Metal source (`rendering-module.md`, "Generic GPU interface and 3D"). Its empty fragment shader (`shaders/`) is what a depth-only pipeline gets: SDL refuses a pipeline without a fragment stage.

Further arguments of `compile_slang_shader` and `compile_sdl_shader` are macros to define, for a variant of one source under a base name of its own. A new shader is a line in each module (in the Vulkan one also its header in the target's `DEPENDS`), plus its rows (`ShaderInterface.cpp`, the shader table of each backend). `slangc` and `glslc` come from `VULKAN_SDK`, else `PATH`, and a configure without them fails. A Slang step tracks the one file it is given: an included file goes into its `DEPENDS`.

## Dependency Notes

- Keep SDL_image wired after SDL in root dependency setup to avoid missing SDL linkage during texture-related builds.
- Document new rendering dependencies in CMake when introducing asset/texture features to prevent drift between code and build config.

## Presets

`CMakePresets.json` (project root) is the single source of build configurations; VS Code CMake Tools, the CLI and the `build` skill all use it.

- Hidden bases are composed via `inherits`: generator (`ninja`), build type (`debug`, `release`), the RmlUi switch (`rmlui`: `ENGINE_UI_RMLUI=ON`, for `macos-rmlui-debug` / `macos-rmlui-release`; no Windows ones until the host is built there), the editor switch (`editor`: `BE_WITH_EDITOR=ON`, for `macos-release-editor` / `windows-msvc-release-editor` / `macos-profile-editor`; listed before `profile` there, because the first preset of `inherits` wins a conflict), the Tracy switch (`tracy`: `ENGINE_PROFILER_TRACY=ON`, for `macos-profile-tracy`), the stats build (`stats`: `ENGINE_PROFILER_STATS=ON`, with `web` for the two `web-*-stats` presets; `stats-alloc` adds `ENGINE_PROFILER_ALLOC=ON` with `release` for `macos-release-stats` / `windows-clang-release-stats`), the profile build (`profile`: `RelWithDebInfo`, asserts and expects off, `BE_WITH_EDITOR=OFF`, `ENGINE_PROFILER` and `ENGINE_PROFILER_ALLOC` on, for `macos-profile`; measured numbers come from it, never from Debug), the thread sanitizer (`tsan`: `ENGINE_SANITIZE=thread`, `RelWithDebInfo` with asserts and expects ON, for `macos-tsan`; its test preset names the suppressions file `cmake/sanitizers/tsan.supp` through `${fileDir}`), coverage (`coverage`: `Debug`, `ENGINE_COVERAGE=ON`, `ENGINE_CCACHE=OFF`, for `macos-coverage`), compiler (`clang`, `msvc`), `no-module-scan` (`CMAKE_CXX_SCAN_FOR_MODULES=OFF`, for `windows-clang-*`: the engine has no C++20 modules, and the scan needs `clang-scan-deps`, which not every LLVM on Windows ships), host `condition` (`host-macos`, `host-windows`). Visible presets are named `<os>-<toolchain>-<type>`.
- Every `binaryDir` is `${sourceDir}/build/${presetName}`. Build presets carry the same host `condition`, so other OSes' presets stay hidden. They name no `targets` (the build is `all`): a game that carries the engine as a submodule includes this file in its own `CMakePresets.json` (`"include": ["engine/CMakePresets.json"]`), and a preset name cannot be defined twice, so a list of the engine's games would break its build.
- `testPresets` mirror the build presets (same names, hidden `test-base` / `test-macos` / `test-windows`) and set `outputOnFailure`; `test-base` leaves out the label `extended`. Each has the siblings `<preset>-all`, `-fast`, `-smoke`, `-scenarios`: one line that inherits a label mixin (`test-all`, ...) before the preset, since the first of `inherits` wins; a new test preset gets the four too (`.claude/rules/build-project.md`, "Tests"). Use `ctest --preset <preset>`.
- Release presets set `ENGINE_ENABLE_ASSERTS=OFF` / `ENGINE_ENABLE_EXPECTS=OFF` explicitly (the logic in `cmake/BagiEngine.cmake` that should do this for `CMAKE_BUILD_TYPE=Release` never fires because `option()` has already defined the cache entries).
- The Windows presets inherit `windows-toolchain` (`toolchainFile` `cmake/toolchains/windows.cmake`), so they run from any shell (`cmake/CLAUDE.md`, "The Windows toolchain"). `windows-clang-*` is the default Windows build (the `build` skill); the MSVC presets are fallbacks.
- Do not put per-machine values (`VULKAN_SDK`, `ENGINE_CCACHE_BASE_DIR`, LLVM paths) in `CMakePresets.json`; use `CMakeUserPresets.json` (git-ignored).
- When adding a preset, add the matching build preset **and test preset** and extend the preset list in `CLAUDE.md` and the `build` skill. The one exception is the web: `web-debug` / `web-release`, `web-debug-single-thread` / `web-release-single-thread` and the stats pair `web-release-stats` / `web-release-single-thread-stats`, and `web-editor` (`web-debug` with the mixin `editor`, listed before `web` because that one sets `BE_WITH_EDITOR=OFF`) (hidden bases `web` and the mixin `web-single-thread`, which sets `ENGINE_SINGLE_THREAD=ON`; the threaded presets set it `OFF` explicitly, so an old build folder is switched back) have a build preset and no test preset, because ctest cannot run wasm and `ENGINE_BUILD_TESTS` is `OFF` there. The same holds for `android-debug` / `android-release` / `android-release-stats` (hidden base `android`; `tools/mobile/tests/test_cmake_android.py` checks them).
- The web presets use Ninja and the Emscripten toolchain file `${fileDir}/external/emsdk/upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake` (`${fileDir}` is the folder of the `CMakePresets.json` that holds the preset: the engine root, also when a game includes the file). They have no `condition` and read no environment variable (`EMSDK` is not used): they are always listed, and with the SDK not installed `cmake --preset web-release` fails with "could not find toolchain file"; the fix is `python CI/scripts/setup_emsdk.py`. Somebody with an SDK of their own overrides `toolchainFile` in `CMakeUserPresets.json`. They set no compiler (the toolchain does) and no per-machine value. `tools/web/tests/test_cmake_web.py` checks them.
- Do not pre-set a variable to `""` before `find_program()`/`find_path()`: the search is skipped (this broke the `glslc` PATH fallback in `src/Modules/Vulkan/CMakeLists.txt`).

## Output Directory Structure

Outputs go under the binary dir (`CMAKE_BINARY_DIR`), which is `build/<preset>` for every preset:
```
build/<preset>/
├── bin/                 # Game executables, test executables (BagiEngineTests, BagiVulkanTests, BagiSdlGpuTests, StressTests, DemoTests, ...), shared libraries
└── lib/                 # Static libraries
```

Example: `build/macos-debug/bin/BagiEngineTests`. A build without a preset (`-B dir`) writes `dir/bin` and `dir/lib`. Multi-config generators (Visual Studio) append the configuration, `bin/<Config>/`. `ctest` runs the gtests from the build folder (`build/<preset>`, `WORKING_DIRECTORY ${CMAKE_BINARY_DIR}`), not from `bin/`.
