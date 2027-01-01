# =============================================================================
# BagiEngine CMake entry point
# =============================================================================
# A top-level project (the engine repository itself, or a game that carries the engine as a
# submodule) includes this file right after project():
#
#   include(<path-to-engine>/cmake/BagiEngine.cmake)
#
# It is include()d, not add_subdirectory()'d, on purpose: the compile definitions, exception flags
# and output directories set here must apply to the game's targets as well.
#
# Public API (defined below): be_add_module, be_add_app_reflection, be_add_app_executable, be_add_headless_executable, be_deploy_vulkan_loader,
# be_add_app_tests, be_add_app_control_tests, be_add_app_tables_check, be_add_app_scenario_tests, be_link_engine, be_force_include_pch.
# =============================================================================
include_guard(GLOBAL)

# Root of the engine checkout (this file lives in <engine>/cmake)
get_filename_component(BAGI_ENGINE_DIR "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)

# The engine version, from the three #define lines that tools/changelog/changelog.py writes; the default VERSION of an app. The header
# is a configure dependency, so a bump reconfigures and the resource and the manifest follow
set(_BAGI_VERSION_HEADER "${BAGI_ENGINE_DIR}/src/Modules/BECore/Utils/EngineVersion.h")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_BAGI_VERSION_HEADER}")
file(STRINGS "${_BAGI_VERSION_HEADER}" _BAGI_VERSION_LINES REGEX "^#define BE_ENGINE_VERSION_(MAJOR|MINOR|PATCH) ")
foreach(_PART MAJOR MINOR PATCH)
    foreach(_LINE ${_BAGI_VERSION_LINES})
        if(_LINE MATCHES "^#define BE_ENGINE_VERSION_${_PART} ([0-9]+)")
            set(_BAGI_VERSION_${_PART} ${CMAKE_MATCH_1})
        endif()
    endforeach()
endforeach()
if("${_BAGI_VERSION_MAJOR}" STREQUAL "" OR "${_BAGI_VERSION_MINOR}" STREQUAL "" OR "${_BAGI_VERSION_PATCH}" STREQUAL "")
    message(FATAL_ERROR "No engine version in ${_BAGI_VERSION_HEADER}")
endif()
set(BAGI_ENGINE_VERSION "${_BAGI_VERSION_MAJOR}.${_BAGI_VERSION_MINOR}.${_BAGI_VERSION_PATCH}")

# =============================================================================
# C++ Standard Configuration
# =============================================================================
# Set C++ standard FIRST, before adding any subdirectories
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# The Emscripten link options, the content package and be_web_configure_target(); only used when ENGINE_TARGET_WEB. First, because
# BagiPlatformOptions.cmake reads BE_WEB_THREAD_POOL_SIZE from it
include(${CMAKE_CURRENT_LIST_DIR}/BagiWeb.cmake)
# Vulkan, the control socket server, static SDL, threads (the web build forces the first three off / on and takes -pthread)
include(${CMAKE_CURRENT_LIST_DIR}/BagiPlatformOptions.cmake)
# THIRD_PARTY_NOTICES.txt next to every game executable (be_add_third_party_notices)
include(${CMAKE_CURRENT_LIST_DIR}/BagiNotices.cmake)
# The version of an app that keeps a changelog of its own (be_app_changelog_version)
include(${CMAKE_CURRENT_LIST_DIR}/BagiAppChangelog.cmake)
# The manifest the export of a desktop game reads (be_add_export_manifest)
include(${CMAKE_CURRENT_LIST_DIR}/BagiExport.cmake)
# The version and the icon of a Windows executable (be_add_windows_resource)
include(${CMAKE_CURRENT_LIST_DIR}/BagiWindowsResource.cmake)
# The shared library a game becomes on Android and the description tools/mobile/android_apk.py packs into an APK
include(${CMAKE_CURRENT_LIST_DIR}/BagiAndroid.cmake)
# ccache in front of the compiler when it is installed (before the first target, so every target gets the launcher)
include(${CMAKE_CURRENT_LIST_DIR}/BagiCompilerCache.cmake)
# clang -ftime-trace on every compile when ENGINE_TIME_TRACE is ON (the preset macos-time-trace; before the first target)
include(${CMAKE_CURRENT_LIST_DIR}/BagiTimeTrace.cmake)
# Sanitizers on every target and the libFuzzer executables (ENGINE_SANITIZE, ENGINE_FUZZ, ENGINE_FUZZ_LIBFUZZER; before the first target, like the cache)
include(${CMAKE_CURRENT_LIST_DIR}/BagiFuzz.cmake)

# =============================================================================
# External Dependencies
# =============================================================================
# Build external libraries directly instead of using a separate SDK build

# EA Libraries (Vendored EABase + EASTL)
message(STATUS "Configuring EA Libraries (vendored)...")
add_subdirectory(${BAGI_ENGINE_DIR}/src/Modules/EABase)

# SDL3 - shared library, static with ENGINE_STATIC_SDL (cmake/BagiPlatformOptions.cmake)
message(STATUS "Configuring SDL3...")
if(ENGINE_STATIC_SDL)
    set(SDL_SHARED OFF CACHE BOOL "Build SDL3 as shared library" FORCE)
    set(SDL_STATIC ON CACHE BOOL "Build SDL3 as static library" FORCE)
else()
    set(SDL_SHARED ON CACHE BOOL "Build SDL3 as shared library" FORCE)
    set(SDL_STATIC OFF CACHE BOOL "Build SDL3 as static library" FORCE)
endif()
set(SDL_TEST OFF CACHE BOOL "Build SDL3 tests" FORCE)
set(SDL_TESTS OFF CACHE BOOL "Build SDL3 tests" FORCE)
if(ENGINE_TARGET_WEB)
    # SDL's default for Emscripten is no pthreads (its "generic" thread stubs: SDL_CreateThread fails, which SDL's own timer and audio
    # code would hit). A threaded page needs the real ones; the single-thread page is built without any (external/SDL/CMakeLists.txt)
    if(ENGINE_SINGLE_THREAD)
        set(SDL_PTHREADS OFF CACHE BOOL "Use POSIX threads for multi-threading" FORCE)
    else()
        set(SDL_PTHREADS ON CACHE BOOL "Use POSIX threads for multi-threading" FORCE)
    endif()
endif()
add_subdirectory(${BAGI_ENGINE_DIR}/external/SDL)
# SDL's own PCH is an absolute path in the generated cmake_pch.h, which ccache hashes: no object of SDL would be shared between
# checkouts. Without the PCH the cold build of SDL takes longer; the cache makes up for it (cmake/BagiCompilerCache.cmake).
if(BE_CCACHE_PCH_LAUNCHER)
    foreach(BE_SDL_TARGET SDL3-shared SDL3-static)
        if(TARGET ${BE_SDL_TARGET})
            set_target_properties(${BE_SDL_TARGET} PROPERTIES DISABLE_PRECOMPILE_HEADERS ON)
        endif()
    endforeach()
endif()

# The vendored imgui CMake file and our modules link the name SDL3-shared; a static SDL keeps it as a shim
if(ENGINE_STATIC_SDL)
    add_library(SDL3-shared INTERFACE)
    target_link_libraries(SDL3-shared INTERFACE SDL3::SDL3-static)
endif()

# SDL3_image
message(STATUS "Configuring SDL3_image...")
set(SDLIMAGE_AVIF OFF CACHE BOOL "" FORCE)
set(SDLIMAGE_VENDORED ON CACHE BOOL "" FORCE)
set(SDLIMAGE_TESTS OFF CACHE BOOL "" FORCE)
set(SDLIMAGE_SAMPLES OFF CACHE BOOL "" FORCE)
if(ENGINE_TARGET_WEB)
    # The page downloads what it is built from, so the formats no game of ours ships stay out: PNG, JPEG, GIF, QOI and XPM are SDL_image's
    # own small decoders (stb_image), while TIFF and WebP are vendored libraries (libtiff, libwebp) of a few hundred KB of wasm
    set(SDLIMAGE_TIF OFF CACHE BOOL "" FORCE)
    set(SDLIMAGE_WEBP OFF CACHE BOOL "" FORCE)
endif()
if(ENGINE_STATIC_SDL)
    # SDL_image follows BUILD_SHARED_LIBS (its own cmake_dependent_option keeps a cache value that is set)
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "Build the library as a shared library" FORCE)
else()
    # Back to SDL_image's own default, in case this build folder was configured with ENGINE_STATIC_SDL=ON before
    set(BUILD_SHARED_LIBS ON CACHE BOOL "Build the library as a shared library" FORCE)
endif()
add_subdirectory(${BAGI_ENGINE_DIR}/external/SDL_image)

# Vulkan-Headers (vendored, include-only - provides Vulkan::Headers target)
message(STATUS "Configuring Vulkan-Headers (vendored)...")
add_subdirectory(${BAGI_ENGINE_DIR}/external/Vulkan-Headers)

# For the vendored libraries that compile math in their includers (Box2D, Jolt): the float rule upstream gives the library
# (src/Modules/box2d/box2d/CMakeLists.txt, "Deterministic math"). Jolt's own target takes it in its wrapper; engine code that includes their
# headers takes it per target or source file, never INTERFACE on the library: every source of a consumer would take it. Set before the
# vendored libraries are added
if(MSVC AND NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    set(BE_DETERMINISTIC_FLOAT_OPTION /fp:precise)
elseif(CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    set(BE_DETERMINISTIC_FLOAT_OPTION /clang:-ffp-contract=off)
else()
    set(BE_DETERMINISTIC_FLOAT_OPTION -ffp-contract=off)
endif()

# Vendored libraries (pugixml, ImGui, fmt, stb, dr_libs, box2d, Jolt, Luau, basisu)
message(STATUS "Configuring vendored libraries...")
add_subdirectory(${BAGI_ENGINE_DIR}/src/Modules/pugixml)
add_subdirectory(${BAGI_ENGINE_DIR}/src/Modules/imgui)
add_subdirectory(${BAGI_ENGINE_DIR}/src/Modules/fmt)
add_subdirectory(${BAGI_ENGINE_DIR}/src/Modules/stb)
add_subdirectory(${BAGI_ENGINE_DIR}/src/Modules/dr_libs)
add_subdirectory(${BAGI_ENGINE_DIR}/src/Modules/box2d)
add_subdirectory(${BAGI_ENGINE_DIR}/src/Modules/JoltPhysics)
# Jolt.cmake makes a PCH of Jolt.h by its absolute path, which ccache hashes (the reason SDL's is off above)
if(BE_CCACHE_PCH_LAUNCHER)
    set_target_properties(Jolt PROPERTIES DISABLE_PRECOMPILE_HEADERS ON)
endif()
add_subdirectory(${BAGI_ENGINE_DIR}/src/Modules/Luau)
add_subdirectory(${BAGI_ENGINE_DIR}/src/Modules/basisu)

# The vendored imgui CMakeLists points at ${CMAKE_SOURCE_DIR}/external/SDL/include, which is only right when
# the engine is the top-level project. Vendored code is not edited, so add the correct path here.
target_include_directories(imgui PRIVATE ${BAGI_ENGINE_DIR}/external/SDL/include)
# Without a platform backend (the tests) a copied text stays in the context, as on macOS: the system clipboard of Windows
# is shared by the tests that run side by side and by the person at the PC. A window takes its functions from SDL
target_compile_definitions(imgui PRIVATE IMGUI_DISABLE_WIN32_DEFAULT_CLIPBOARD_FUNCTIONS)
# ImGui's parser reads the fonts of a project: the header holds it to what BECore/Text/Font.cpp does for the engine's copy
target_include_directories(imgui PRIVATE ${BAGI_ENGINE_DIR}/src)
target_compile_definitions(imgui PRIVATE IMGUI_STB_TRUETYPE_FILENAME="Widgets/ImGuiStbTrueType.h")
# The renderer backend of the SDL GPU module, named here and not in the vendored file, which stays as it is
if(ENGINE_WITH_SDL_GPU)
    target_sources(imgui PRIVATE ${BAGI_ENGINE_DIR}/src/Modules/imgui/backends/imgui_impl_sdlgpu3.cpp)
endif()

# Group external libraries in IDE
set_target_properties(SDL3-shared PROPERTIES FOLDER "External")
set_target_properties(fmt PROPERTIES FOLDER "External")

# MSVC: fmt rejects a non-UTF-8 execution charset (static_assert in fmt/base.h). The vendored libraries are
# added before the global compile options below, so fmt gets /utf-8 here; PUBLIC carries it to every user.
if(MSVC)
    target_compile_options(fmt PUBLIC /utf-8)
endif()

# Export compile commands for IntelliSense and other tools
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set_property(GLOBAL PROPERTY USE_FOLDERS ON)

# =============================================================================
# Compiler Detection and Configuration
# =============================================================================
if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang" OR CMAKE_CXX_COMPILER_ID STREQUAL "AppleClang")
    message(STATUS "Compiler: ${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}")
    add_compile_definitions(COMPILER_CLANG)
elseif(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    message(STATUS "Compiler: GCC ${CMAKE_CXX_COMPILER_VERSION}")
    add_compile_definitions(COMPILER_GCC)
elseif(CMAKE_CXX_COMPILER_ID MATCHES "MSVC")
    message(STATUS "Compiler: MSVC ${CMAKE_CXX_COMPILER_VERSION}")
    add_compile_definitions(COMPILER_MSVC)
    # Sources are UTF-8 (fmt needs it too, see the fmt target above)
    add_compile_options(/utf-8)
    # The conforming preprocessor: the traditional one passes __VA_ARGS__ on as ONE argument, so
    # ASSERT(expr, "msg") picked the one-argument form and tested !(expr, "msg"), which never fires
    add_compile_options(/Zc:preprocessor)
else()
    message(STATUS "Compiler: ${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}")
endif()

# =============================================================================
# Exception Handling Configuration
# =============================================================================
option(ENGINE_NO_EXCEPTIONS "Disable C++ exceptions" ON)

if(ENGINE_NO_EXCEPTIONS)
    message(STATUS "C++ exceptions: DISABLED")
    add_compile_definitions(ENGINE_NO_EXCEPTIONS=1)
    add_compile_definitions(EASTL_EXCEPTIONS_ENABLED=0)
    # Left to guess, fmt reads _HAS_EXCEPTIONS under cl, which the MSVC library sets to 1 whatever the flags, and uses `try` under /EHs-c-
    add_compile_definitions(FMT_USE_EXCEPTIONS=0)

    if(NOT MSVC)
        add_compile_options(-fno-exceptions)
    else()
        # MSVC: /EHs-c- disables exceptions
        string(REPLACE "/EHsc" "" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")
        add_compile_options(/EHs-c-)
    endif()
else()
    message(STATUS "C++ exceptions: ENABLED")
endif()

# =============================================================================
# Tests (GoogleTest)
# =============================================================================
# Added after the exception options above on purpose: gtest then inherits the same
# -fno-exceptions / ENGINE_NO_EXCEPTIONS as the test translation units.
option(ENGINE_BUILD_TESTS "Build the gtest executables (BagiEngineTests and the app test executables)" ON)
# How be_add_app_tests registers a gtest executable with ctest (the function's comment says why shards are the default)
option(ENGINE_TESTS_PER_CASE "One ctest entry and process per gtest case instead of ENGINE_TEST_SHARDS shards" OFF)
set(ENGINE_TEST_SHARDS 16 CACHE STRING "ctest entries (gtest shards) per gtest executable")
if(NOT ENGINE_TEST_SHARDS MATCHES "^[1-9][0-9]*$")
    message(FATAL_ERROR "ENGINE_TEST_SHARDS must be a positive integer, not '${ENGINE_TEST_SHARDS}'")
endif()
# The ctest limit of every entry that starts an app, an app's own included: only a hang may reach it, so it stays above a slow passing
# run plus one hung step, whose own limit then fails first and names the cause where ctest's does not
set(BE_APP_TEST_TIMEOUT 600)

if(ENGINE_BUILD_TESTS OR ENGINE_WEB_GL_TESTS OR ENGINE_WEB_GPU_TESTS)
    if(NOT EXISTS "${BAGI_ENGINE_DIR}/external/googletest/CMakeLists.txt")
        message(FATAL_ERROR "GoogleTest submodule is missing. Run: git submodule update --init external/googletest "
                            "(or configure with -DENGINE_BUILD_TESTS=OFF to skip the tests).")
    endif()
    message(STATUS "Configuring GoogleTest...")
    enable_testing()
    set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
    set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
    # MSVC: gtest defaults to the static CRT (/MT) while the engine uses /MD
    set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
    # SDL_image turns the cache BUILD_SHARED_LIBS on; gtest would follow and become a gtest.dll that nobody copies
    # next to the test executables (Windows: they do not start, 0xc0000135). A normal variable hides the cache
    # one for gtest alone, unset() shows it again.
    set(BUILD_SHARED_LIBS OFF)
    add_subdirectory(${BAGI_ENGINE_DIR}/external/googletest)
    unset(BUILD_SHARED_LIBS)
    set_target_properties(gtest PROPERTIES FOLDER "External")
    # MSVC: the global /EHs-c- above overrides gtest's own -EHsc, so its STL headers (with exceptions, as in
    # every target here) warn C4530, which gtest's /WX turns into an error. The engine and the tests compile
    # the same way with the warning; silence it for gtest only. (_HAS_EXCEPTIONS=0 everywhere is not the fix:
    # EASTL then switches RTTI off, EASTL_RTTI_ENABLED 0, and eastl::dynamic_pointer_cast is gone.)
    if(MSVC AND ENGINE_NO_EXCEPTIONS)
        target_compile_options(gtest PRIVATE /wd4530)
        target_compile_options(gtest_main PRIVATE /wd4530)
    endif()
endif()

# =============================================================================
# RmlUi (vendored, optional)
# =============================================================================
# Added after the exception options above on purpose, like GoogleTest. It is the third candidate for how UI screens
# are authored (src/Modules/BECore/UI/AuthoringDecision.md); with the option ON the RmlUiHost module (its host, below) is built
# and linked into every executable.
option(ENGINE_UI_RMLUI "Build the vendored RmlUi and its host module RmlUiHost (a candidate for authoring UI screens)" OFF)

if(ENGINE_UI_RMLUI)
    message(STATUS "Configuring RmlUi (vendored)...")
    add_subdirectory(${BAGI_ENGINE_DIR}/src/Modules/RmlUi)
endif()

# =============================================================================
# Platform Detection
# =============================================================================
if(ENGINE_TARGET_WEB)
    # PLATFORM_WEB is defined in cmake/BagiPlatformOptions.cmake; Emscripten is not Linux, so it comes before the chain
    message(STATUS "Platform: Web")
elseif(ENGINE_TARGET_ANDROID)
    # PLATFORM_ANDROID is defined in cmake/BagiPlatformOptions.cmake; Android is Linux to CMake's APPLE / WIN32 checks, so it comes before the chain
    message(STATUS "Platform: Android")
elseif(WIN32)
    add_compile_definitions(PLATFORM_WINDOWS)
    message(STATUS "Platform: Windows")
elseif(APPLE)
    add_compile_definitions(PLATFORM_MACOS)
    message(STATUS "Platform: macOS")
else()
    add_compile_definitions(PLATFORM_LINUX)
    message(STATUS "Platform: Linux")
endif()

# =============================================================================
# Output Directories Configuration
# =============================================================================
# Everything a target writes goes under the binary dir of the build: build/<preset> for a preset (CMakePresets.json),
# whatever -B names without one. Debug and Release presets therefore never share files, and a game that carries the
# engine as a submodule gets the folders in its own build/. A multi-config generator (Visual Studio) appends <Config>
# to each of these paths, which is CMake's own rule.
# The shared libraries stay with the executables (CMAKE_LIBRARY_OUTPUT_DIRECTORY is bin too): the Windows DLLs are copied
# next to the exe and the Vulkan loader is found through @executable_path.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

message(STATUS "Output directory: ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}")

# =============================================================================
# Assert System Options
# =============================================================================
option(ENGINE_ENABLE_ASSERTS "Enable ASSERT macros" ON)
option(ENGINE_ENABLE_EXPECTS "Enable EXPECT macros" ON)

# In Release builds, disable asserts by default (can be overridden)
if(CMAKE_BUILD_TYPE STREQUAL "Release")
    if(NOT DEFINED CACHE{ENGINE_ENABLE_ASSERTS})
        set(ENGINE_ENABLE_ASSERTS OFF CACHE BOOL "Enable ASSERT macros" FORCE)
    endif()
    if(NOT DEFINED CACHE{ENGINE_ENABLE_EXPECTS})
        set(ENGINE_ENABLE_EXPECTS OFF CACHE BOOL "Enable EXPECT macros" FORCE)
    endif()
endif()

# Pass defines to code
if(ENGINE_ENABLE_ASSERTS)
    add_compile_definitions(ENGINE_ENABLE_ASSERTS=1)
    message(STATUS "Asserts: ENABLED")
else()
    add_compile_definitions(ENGINE_ENABLE_ASSERTS=0)
    message(STATUS "Asserts: DISABLED")
endif()

if(ENGINE_ENABLE_EXPECTS)
    add_compile_definitions(ENGINE_ENABLE_EXPECTS=1)
    message(STATUS "Expects: ENABLED")
else()
    add_compile_definitions(ENGINE_ENABLE_EXPECTS=0)
    message(STATUS "Expects: DISABLED")
endif()

# =============================================================================
# Editor Option
# =============================================================================
# BE_WITH_EDITOR decides whether the build contains the editor: the panels under src/Widgets
# (ConfigEditor, EditorLayout, SceneEditor, TextureEditor, Viewport) and the tests of those panels.
#   AUTO (default): ON, except in a single-config build of type Release, RelWithDebInfo or MinSizeRel, where it is OFF.
#                   So a Debug build has the editor and a Release build does not.
#   ON:             the editor is built (also in Release).
#   OFF:            the editor is not built. A Debug build ignores it (WARNING, the editor is built anyway):
#                   Debug builds always include the editor.
# A web or mobile build is the exception to AUTO and to the Debug rule: it has the editor only with ON (the presets web-editor
# and android-editor), so a page or an APK never carries it by accident.
# A multi-config generator (Visual Studio, Ninja Multi-Config) picks the configuration at build time, but the sources
# are picked now, so there AUTO means ON; use -DBE_WITH_EDITOR=OFF for a build without the editor.
# The result is the variable BE_EDITOR_ENABLED (used by src/CMakeLists.txt and tests/CMakeLists.txt) and the
# compile definition BE_WITH_EDITOR=1|0 on every target. ImGui and ImGuiWidget stay in every build.
set(BE_WITH_EDITOR "AUTO" CACHE STRING "Build the editor panels: AUTO (ON, except OFF in a single-config Release/RelWithDebInfo/MinSizeRel build), ON or OFF. Debug always has the editor; a web or mobile build has it only with ON")
set_property(CACHE BE_WITH_EDITOR PROPERTY STRINGS AUTO ON OFF)

string(TOUPPER "${BE_WITH_EDITOR}" BE_WITH_EDITOR_VALUE)
get_property(BE_IS_MULTI_CONFIG GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)

if(BE_WITH_EDITOR_VALUE STREQUAL "ON")
    set(BE_EDITOR_ENABLED TRUE)
elseif(BE_WITH_EDITOR_VALUE STREQUAL "OFF")
    set(BE_EDITOR_ENABLED FALSE)
    if(NOT BE_IS_MULTI_CONFIG AND NOT ENGINE_TARGET_WEB AND NOT ENGINE_TARGET_MOBILE AND CMAKE_BUILD_TYPE STREQUAL "Debug")
        message(WARNING "BE_WITH_EDITOR=OFF is ignored in a Debug build: Debug builds always include the editor")
        set(BE_EDITOR_ENABLED TRUE)
    endif()
elseif(BE_WITH_EDITOR_VALUE STREQUAL "AUTO")
    set(BE_EDITOR_ENABLED TRUE)
    if(NOT BE_IS_MULTI_CONFIG AND CMAKE_BUILD_TYPE MATCHES "^(Release|RelWithDebInfo|MinSizeRel)$")
        set(BE_EDITOR_ENABLED FALSE)
    endif()
else()
    message(FATAL_ERROR "BE_WITH_EDITOR is '${BE_WITH_EDITOR}'; it must be AUTO, ON or OFF")
endif()

if((ENGINE_TARGET_WEB OR ENGINE_TARGET_MOBILE) AND BE_EDITOR_ENABLED AND NOT BE_WITH_EDITOR_VALUE STREQUAL "ON")
    message(STATUS "Editor: a web or mobile build has the editor panels only with BE_WITH_EDITOR=ON, forced off")
    set(BE_EDITOR_ENABLED FALSE)
endif()

if(BE_EDITOR_ENABLED)
    add_compile_definitions(BE_WITH_EDITOR=1)
    # The chat windows' screen model (Widgets/Terminal); a build without the editor carries no libvterm
    add_subdirectory(${BAGI_ENGINE_DIR}/external/libvterm)
    message(STATUS "Editor: ENABLED (BE_WITH_EDITOR=${BE_WITH_EDITOR_VALUE})")
else()
    add_compile_definitions(BE_WITH_EDITOR=0)
    message(STATUS "Editor: DISABLED (BE_WITH_EDITOR=${BE_WITH_EDITOR_VALUE})")
endif()

# The folders of src/Widgets that hold the editor, as a regex alternation: src/CMakeLists.txt leaves them out of a build without the editor,
# and tests/CMakeLists.txt the tests that include their headers
set(BE_EDITOR_WIDGET_FOLDERS "AppDocuments|AppPanel|ArtGen|Artifacts|AssetBrowser|AssetInspector|ConfigEditor|Console|EditorLayout|Export|Feedback|FieldDrawers|FileChanges|McpConnect|PanelAssets|ParticleEditor|PhysicsPanel|PoolStrings|Profiler|Projects|RemoteEditor|Scenarios|SceneEditor|Shaders|SheetPanel|StringTable|Terminal|TextureEditor|ThemeEditor|Todo|Viewport")

# =============================================================================
# Python Virtual Environment Detection
# =============================================================================
# Use Python from .venv/ if it exists, otherwise system Python
# This ensures all dependencies (clang, jinja2) are available. The venv's layout is the host's: WIN32 is false in a web or Android
# build made on Windows

if(CMAKE_HOST_WIN32)
    set(VENV_PYTHON "${BAGI_ENGINE_DIR}/.venv/Scripts/python.exe")
else()
    set(VENV_PYTHON "${BAGI_ENGINE_DIR}/.venv/bin/python3")
endif()

if(EXISTS ${VENV_PYTHON})
    set(Python3_EXECUTABLE ${VENV_PYTHON} CACHE FILEPATH "Python interpreter from venv" FORCE)
    message(STATUS "Using Python from venv: ${VENV_PYTHON}")
else()
    message(STATUS "Venv not found at ${VENV_PYTHON}, using system Python")
    message(STATUS "  Hint: Run 'CI/setup_venv.bat' (Windows) or 'CI/setup_venv.sh' to create venv")
endif()

# =============================================================================
# Build helpers shared by the engine modules, games and tests
# =============================================================================

# The PCH instantiates the templates it only declares (Clang's -fpch-instantiate-templates), once, when it is built; without the
# option every TU that loads the PCH instantiates them again (the fmt and std::format rows of time_trace_report.py).
# CMake adds the option to the PCH compile itself (property PCH_INSTANTIATE_TEMPLATES, ON by default) for Clang >= 11, Emscripten
# included, and not for AppleClang, which its Modules/Compiler/Clang.cmake leaves out although AppleClang 17 has the option. MSVC
# and GCC have no such option and get nothing. The variable is internal to CMake's compiler modules (checked with CMake 4.2.1);
# if a newer CMake renames it, the only symptom is the compile times coming back.
if(CMAKE_CXX_COMPILER_ID STREQUAL "AppleClang")
    set(CMAKE_CXX_COMPILE_OPTIONS_INSTANTIATE_TEMPLATES_PCH -fpch-instantiate-templates)
endif()

# be_force_include_pch(<target>)
# Force-includes BECore/pch.h so sources can rely on it without including it themselves. The target
# must also reuse a PCH that starts with it: target_precompile_headers(<target> REUSE_FROM BECoreModule), or
# BagiTestPch (BECore/pch.h and gtest) for a gtest target.
function(be_force_include_pch TARGET_NAME)
    if(MSVC)
        # One argument without quotes: in the form /FI"..." CMake keeps the quotes and cl looks for a file of that name
        target_compile_options(${TARGET_NAME} PRIVATE /FIBECore/pch.h)
    else()
        target_compile_options(${TARGET_NAME} PRIVATE -include "BECore/pch.h")
    endif()
endfunction()

# be_add_module(<Name> [LINK <libs>...])
# STATIC library <Name>Module from <current dir>/src/**.{cpp,h}. Include root is <current dir>/src, so
# src/<Name>/Foo.h is reached as <Name>/Foo.h. Reuses the PCH of BECoreModule.
function(be_add_module NAME)
    cmake_parse_arguments(ARG "" "" "LINK" ${ARGN})
    set(TARGET_NAME ${NAME}Module)

    file(GLOB_RECURSE MODULE_SOURCES
        "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h"
    )

    add_library(${TARGET_NAME} STATIC ${MODULE_SOURCES})
    source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}/src" PREFIX "${NAME}" FILES ${MODULE_SOURCES})
    set_target_properties(${TARGET_NAME} PROPERTIES FOLDER "Modules")

    target_precompile_headers(${TARGET_NAME} REUSE_FROM BECoreModule)
    be_force_include_pch(${TARGET_NAME})

    target_include_directories(${TARGET_NAME} PUBLIC
        ${BAGI_ENGINE_DIR}/src
        ${BAGI_ENGINE_DIR}/src/Modules
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_BINARY_DIR}
    )

    # IMGUI_VULKAN_AVAILABLE must match BECoreModule, otherwise the reused PCH is rejected.
    target_compile_definitions(${TARGET_NAME} PRIVATE IMGUI_VULKAN_AVAILABLE=1 REFLECTION_GENERATED=1)

    target_link_libraries(${TARGET_NAME} PUBLIC ${ARG_LINK})
endfunction()

# be_link_engine(<target> [WITH_RUNTIME])
# Links the engine core with WHOLE_ARCHIVE: registration code (AbstractFactory) lives in static
# initializers, which the linker would drop from a plain static library. WITH_RUNTIME adds the pieces
# an executable needs on top: renderer backends, game infrastructure and the application/editor runtime.
function(be_link_engine TARGET_NAME)
    cmake_parse_arguments(ARG "WITH_RUNTIME" "" "" ${ARGN})

    target_link_libraries(${TARGET_NAME} PRIVATE
        $<LINK_LIBRARY:WHOLE_ARCHIVE,BECoreModule>
        $<LINK_LIBRARY:WHOLE_ARCHIVE,EventsModule>
        $<LINK_LIBRARY:WHOLE_ARCHIVE,TaskSystemModule>
        $<LINK_LIBRARY:WHOLE_ARCHIVE,PhysicsModule>
    )

    # The main thread's stack of macOS and Linux (8 MB) on Windows too, whose default is 1 MB: a script's re-entry into C++ is bounded by
    # Luau's count of nested C calls, which an unoptimised Debug frame of cl outgrows long before that count, and ends as a crash, not
    # as the script's "stack overflow" error. AddressSanitizer's redzones make those frames several times larger again, so its build
    # reserves more; not without need, because on Windows it clears the shadow of a thread's whole reserve at every thread. Apple
    # clang's instrumented frames are larger than the Windows ones, so macOS takes its own size; only the linker sets it there
    # (ulimit -s does not help)
    if(WIN32)
        set(BE_STACK_BYTES 8388608)
        if("address" IN_LIST BE_SANITIZERS)
            set(BE_STACK_BYTES 33554432)
        endif()
        target_link_options(${TARGET_NAME} PRIVATE "LINKER:/STACK:${BE_STACK_BYTES}")
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Darwin" AND "address" IN_LIST BE_SANITIZERS)
        # ld reads the size as hexadecimal
        target_link_options(${TARGET_NAME} PRIVATE "LINKER:-stack_size,0x8000000")
    endif()

    # ScriptComponent registers in a static initializer as well: every game can name it in a scene file
    target_link_libraries(${TARGET_NAME} PRIVATE $<LINK_LIBRARY:WHOLE_ARCHIVE,LuauHostModule>)

    # The component of the RmlUi host registers in a static initializer too
    if(TARGET RmlUiHostModule)
        target_link_libraries(${TARGET_NAME} PRIVATE $<LINK_LIBRARY:WHOLE_ARCHIVE,RmlUiHostModule>)
    endif()

    if(ARG_WITH_RUNTIME)
        target_link_libraries(${TARGET_NAME} PRIVATE
            $<LINK_LIBRARY:WHOLE_ARCHIVE,SDLModule>
            $<LINK_LIBRARY:WHOLE_ARCHIVE,AppsModule>
            $<LINK_LIBRARY:WHOLE_ARCHIVE,RuntimeModule>
        )
        if(ENGINE_WITH_VULKAN)
            target_link_libraries(${TARGET_NAME} PRIVATE $<LINK_LIBRARY:WHOLE_ARCHIVE,VulkanModule>)
        endif()
        if(TARGET SdlGpuModule)
            target_link_libraries(${TARGET_NAME} PRIVATE $<LINK_LIBRARY:WHOLE_ARCHIVE,SdlGpuModule>)
        endif()
        if(TARGET WebGlModule)
            target_link_libraries(${TARGET_NAME} PRIVATE $<LINK_LIBRARY:WHOLE_ARCHIVE,WebGlModule>)
        endif()
        if(TARGET WebGpuModule)
            target_link_libraries(${TARGET_NAME} PRIVATE $<LINK_LIBRARY:WHOLE_ARCHIVE,WebGpuModule>)
        endif()
    endif()
endfunction()

# Runtime DLLs/dylibs next to an executable, platform linker settings.
# be_deploy_runtime_libs(<target>)
function(be_deploy_runtime_libs TARGET_NAME)
    if(WIN32)
        # Paths over 260 characters, where the machine allows them too (LongPathsEnabled in the registry)
        target_sources(${TARGET_NAME} PRIVATE ${BAGI_ENGINE_DIR}/cmake/windows/LongPaths.manifest)
    endif()
    # A static SDL has no DLL to copy
    if(WIN32 AND NOT ENGINE_STATIC_SDL)
        foreach(_sdl_target SDL3-shared SDL3_image-shared)
            if(TARGET ${_sdl_target})
                add_custom_command(TARGET ${TARGET_NAME} POST_BUILD
                    COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    $<TARGET_FILE:${_sdl_target}>
                    $<TARGET_FILE_DIR:${TARGET_NAME}>
                )
            endif()
        endforeach()
    endif()
endfunction()

# ctest <Name>ThirdPartyNotices: the file be_add_third_party_notices wrote for <Name> still says what the tables say
function(be_add_notices_test NAME APP_NOTICES)
    cmake_parse_arguments(ARG "PER_TARGET" "" "" ${ARGN})
    if(NOT ENGINE_BUILD_TESTS OR NOT Python3_FOUND)
        return()
    endif()
    set(_PER_TARGET "")
    if(ARG_PER_TARGET)
        set(_PER_TARGET PER_TARGET)
    endif()
    be_third_party_notices_file(_NOTICES_FILE ${NAME} ${_PER_TARGET})
    # Skips (77) while the executable has not been built, like the control smoke test
    set(_NOTICES_VERIFY ${Python3_EXECUTABLE} ${BAGI_ENGINE_DIR}/CI/scripts/third_party_notices_bundle.py verify
        --root ${BAGI_ENGINE_DIR} --bundle "${_NOTICES_FILE}" --skip-missing ${BE_NOTICES_PLATFORM_ARGS})
    if(APP_NOTICES)
        list(APPEND _NOTICES_VERIFY --app-notices "${APP_NOTICES}")
    endif()
    add_test(NAME ${NAME}ThirdPartyNotices COMMAND ${_NOTICES_VERIFY})
    set_tests_properties(${NAME}ThirdPartyNotices PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60 LABELS smoke)
endfunction()

# be_add_headless_executable(<Name> SOURCES <files>... [LINK <targets>...] [NOTICES <file>])
# A console program on the engine core, with no window and no Application (the room server): its own main(), the engine
# core with WHOLE_ARCHIVE (be_link_engine without WITH_RUNTIME: no renderer, no SDL runtime) and AppsModule. LINK adds the
# program's own modules as ordinary static libraries. It reuses the PCH of BECoreModule like every other target.
# Its third-party notices are <Name>.notices.txt next to it (cmake/BagiNotices.cmake, PER_TARGET: it shares the folder with games).
# NOTICES (default <top-level source dir>/THIRD_PARTY_NOTICES.md when it exists): the app's own table for that file.
function(be_add_headless_executable NAME)
    cmake_parse_arguments(ARG "" "NOTICES" "SOURCES;LINK" ${ARGN})

    add_executable(${NAME} ${ARG_SOURCES})
    source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}" PREFIX "${NAME}" FILES ${ARG_SOURCES})

    target_include_directories(${NAME} PRIVATE ${BAGI_ENGINE_DIR}/src ${CMAKE_BINARY_DIR})

    target_precompile_headers(${NAME} REUSE_FROM BECoreModule)
    be_force_include_pch(${NAME})

    # IMGUI_VULKAN_AVAILABLE must match BECoreModule, otherwise the reused PCH is rejected
    target_compile_definitions(${NAME} PRIVATE IMGUI_VULKAN_AVAILABLE=1 REFLECTION_GENERATED=1)

    be_link_engine(${NAME})
    target_link_libraries(${NAME} PRIVATE AppsModule ${ARG_LINK})

    if(APPLE)
        set_target_properties(${NAME} PROPERTIES
            BUILD_RPATH "@executable_path"
            INSTALL_RPATH "@executable_path"
        )
    endif()

    be_deploy_runtime_libs(${NAME})

    be_app_notices_table(_APP_NOTICES "${CMAKE_SOURCE_DIR}" "${ARG_NOTICES}")
    set(_NOTICES_ARGS "")
    if(_APP_NOTICES)
        set(_NOTICES_ARGS APP_NOTICES "${_APP_NOTICES}")
    endif()
    be_add_third_party_notices(${NAME} PER_TARGET ${_NOTICES_ARGS})
    be_add_notices_test(${NAME} "${_APP_NOTICES}" PER_TARGET)
endfunction()

# be_add_native_programs(<target> GENERATOR <tool target> [ARGS <args>...] [DEPENDS <files>...])
# Adds the generated C++ of the target's computed values to the target: a custom command runs the tool
# `<tool> --emit-native-programs=<build dir>/Generated/<target>.native.cpp <args>` (the tool compiles the content's formulas and writes one
# function per program: src/Modules/BECore/Values/Programs/Native/CLAUDE.md), and the output is a source of <target>. The command depends on the
# tool, which links the engine, so a change of the engine (a kernel, the generator) regenerates the file. At run time a program binds to its function only
# when the code is equal, so a stale file costs speed, never a wrong answer.
# The file is compiled without floating-point contraction (-ffp-contract=off, /fp:precise for plain MSVC): the functions inline the kernels of the
# interpreter, and a fused multiply-add across two of them would give another last bit than the interpreter does. It reuses the PCH of the target
# like its other sources. Nothing is added on the web and when cross-compiling (the tool could not run): the target keeps the interpreter, one status line says so.
function(be_add_native_programs TARGET_NAME)
    cmake_parse_arguments(ARG "" "GENERATOR" "ARGS;DEPENDS" ${ARGN})
    if(NOT ARG_GENERATOR)
        message(FATAL_ERROR "be_add_native_programs(${TARGET_NAME}): GENERATOR is required")
    endif()
    if(ENGINE_TARGET_WEB OR CMAKE_CROSSCOMPILING)
        message(STATUS "Native programs: ${TARGET_NAME} runs the interpreter (the generator cannot run in this build)")
        return()
    endif()

    set(NATIVE_SOURCE "${CMAKE_BINARY_DIR}/Generated/${TARGET_NAME}.native.cpp")
    file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/Generated")
    add_custom_command(
        OUTPUT ${NATIVE_SOURCE}
        COMMAND $<TARGET_FILE:${ARG_GENERATOR}> --emit-native-programs=${NATIVE_SOURCE} ${ARG_ARGS}
        DEPENDS ${ARG_GENERATOR} ${ARG_DEPENDS}
        COMMENT "Generating the native programs of ${TARGET_NAME}"
        VERBATIM
    )
    target_sources(${TARGET_NAME} PRIVATE ${NATIVE_SOURCE})
    # A source file's properties belong to the directory that sets them: the target's, not the caller's
    set_source_files_properties(${NATIVE_SOURCE} TARGET_DIRECTORY ${TARGET_NAME} PROPERTIES
        GENERATED TRUE
        COMPILE_OPTIONS "$<IF:$<CXX_COMPILER_ID:MSVC>,/fp:precise,-ffp-contract=off>"
    )
endfunction()

# =============================================================================
# Reflection System
# =============================================================================
# Find Python for the reflection code generator
find_package(Python3 COMPONENTS Interpreter)

# Engine target whose reflected classes are the base for every game (factory bases such as IComponent, IApp)
set(BAGI_ENGINE_REFLECTION_TARGET BECoreModule)

if(Python3_FOUND)
    message(STATUS "Python3 found: ${Python3_EXECUTABLE}")

    # Directory for generated reflection files
    # Use CMAKE_BINARY_DIR so generated files go into the actual build directory
    # (e.g., build/<preset>/Generated, or <-B dir>/Generated without a preset)
    # Use "Generated" with capital G so include path is <Generated/File.gen.hpp>
    set(REFLECTION_GENERATED_DIR "${CMAKE_BINARY_DIR}/Generated" CACHE PATH "Directory for generated reflection files")
    file(MAKE_DIRECTORY ${REFLECTION_GENERATED_DIR})

    # Meta-Generator script path (regex-based parsing; it needs Jinja2 for its templates)
    set(META_GENERATOR_SCRIPT "${BAGI_ENGINE_DIR}/CI/meta_generator/meta_generator.py")

    # Runs meta_generator.py for TARGET_NAME with the given extra arguments, then adds the .gen.hpp files
    # listed in the generator's manifest to the target. Only the files this target owns are added: the
    # engine and every game share REFLECTION_GENERATED_DIR, so globbing it would mix them up.
    function(_be_run_meta_generator TARGET_NAME)
        if(NOT EXISTS ${META_GENERATOR_SCRIPT})
            message(FATAL_ERROR "Meta-generator script not found: ${META_GENERATOR_SCRIPT}")
        endif()

        message(STATUS "Running meta_generator for ${TARGET_NAME}...")

        # One cache per target: a game's cache also holds the parsed engine headers
        set(META_CACHE_DIR "${CMAKE_BINARY_DIR}/.meta_cache/${TARGET_NAME}")
        set(META_MANIFEST "${META_CACHE_DIR}/generated_files.txt")
        file(MAKE_DIRECTORY "${META_CACHE_DIR}")

        execute_process(
            COMMAND ${Python3_EXECUTABLE} -u ${META_GENERATOR_SCRIPT}
                ${ARGN}
                --output-dir "${REFLECTION_GENERATED_DIR}"
                --cache-dir "${META_CACHE_DIR}"
                --manifest "${META_MANIFEST}"
            RESULT_VARIABLE META_GEN_RESULT
            WORKING_DIRECTORY ${BAGI_ENGINE_DIR}
        )

        if(NOT META_GEN_RESULT EQUAL 0)
            message(FATAL_ERROR "Meta-generator failed for ${TARGET_NAME}:\n"
                "  Exit code: ${META_GEN_RESULT}\n"
                "  See output above for details."
            )
        endif()

        file(STRINGS "${META_MANIFEST}" GENERATED_FILES)

        if(GENERATED_FILES)
            set_source_files_properties(${GENERATED_FILES} PROPERTIES GENERATED TRUE)
            target_sources(${TARGET_NAME} PRIVATE ${GENERATED_FILES})
            list(LENGTH GENERATED_FILES GEN_COUNT)
            message(STATUS "Reflection enabled for ${TARGET_NAME}: ${GEN_COUNT} files generated")
        endif()

        # Add CMAKE_BINARY_DIR to include paths so <Generated/File.gen.hpp> works
        target_include_directories(${TARGET_NAME} PRIVATE ${CMAKE_BINARY_DIR})

        # Define REFLECTION_GENERATED so code can detect generated files are available
        target_compile_definitions(${TARGET_NAME} PRIVATE REFLECTION_GENERATED=1)
    endfunction()

    # add_reflection_target(<Target>)
    # Engine-side reflection. Dirs are read from CI/meta_generator/reflection_targets.json for <Target>.
    # Do not use it for game modules (see be_add_app_reflection): the file lists engine directories only.
    #
    # This will:
    #   1. Run meta_generator.py with caching (only re-parses changed files)
    #   2. Generate .gen.hpp files in ${REFLECTION_GENERATED_DIR}
    #   3. Add the generated files of this target to its sources
    function(add_reflection_target TARGET_NAME)
        _be_run_meta_generator(${TARGET_NAME} --target ${TARGET_NAME} --project-root ${BAGI_ENGINE_DIR})
    endfunction()

    # be_add_app_reflection(<Target> [SOURCE_DIRS <dirs>...] [INCLUDE_DIRS <dirs>...])
    # Reflection for a game module. Scans SOURCE_DIRS (default <current dir>/src) for BE_CLASS / BE_REFLECT_FIELD;
    # the engine's reflected headers are parsed as reference only, so factory bases such as IComponent or IApp
    # are known and the game's classes register with them. Generated files go to the shared Generated/ dir.
    # INCLUDE_DIRS (default <current dir>/src) are used to compute the #include path of the game's headers.
    function(be_add_app_reflection TARGET_NAME)
        cmake_parse_arguments(ARG "" "" "SOURCE_DIRS;INCLUDE_DIRS" ${ARGN})
        if(NOT ARG_SOURCE_DIRS)
            set(ARG_SOURCE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/src)
        endif()
        if(NOT ARG_INCLUDE_DIRS)
            set(ARG_INCLUDE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/src)
        endif()

        set(META_ARGS "")
        foreach(DIR ${ARG_SOURCE_DIRS})
            list(APPEND META_ARGS --source-dir ${DIR})
        endforeach()
        foreach(DIR ${ARG_INCLUDE_DIRS})
            list(APPEND META_ARGS --include-dir ${DIR})
        endforeach()
        list(APPEND META_ARGS --reference-target ${BAGI_ENGINE_REFLECTION_TARGET} --project-root ${BAGI_ENGINE_DIR})

        _be_run_meta_generator(${TARGET_NAME} ${META_ARGS})
    endfunction()
else()
    message(WARNING "Python3 not found - reflection code generation will be disabled")

    # Stub functions when Python is not available
    function(add_reflection_target TARGET_NAME)
        message(WARNING "add_reflection_target: Skipped (Python3 not found)")
    endfunction()

    function(be_add_app_reflection TARGET_NAME)
        message(WARNING "be_add_app_reflection: Skipped (Python3 not found)")
    endfunction()
endif()

# =============================================================================
# Engine modules
# =============================================================================
# BECoreModule must be declared first: the other modules use its PCH
add_subdirectory(${BAGI_ENGINE_DIR}/src/Modules/BECore)
add_subdirectory(${BAGI_ENGINE_DIR}/src/Modules/Events)
add_subdirectory(${BAGI_ENGINE_DIR}/src/Modules/TaskSystem)
add_subdirectory(${BAGI_ENGINE_DIR}/src/Modules/Physics)
if(ENGINE_WITH_REMOTE_CONTROL)
    add_subdirectory(${BAGI_ENGINE_DIR}/src/Modules/RemoteControl)
endif()
add_subdirectory(${BAGI_ENGINE_DIR}/src/Modules/SDL)

# The Vulkan SDK of this machine: on Windows its Lib/vulkan-1.lib and Bin/vulkan-1.dll (else the vendored external/Vulkan-Loader), on a desktop
# its glslc. Empty takes the VULKAN_SDK the SDK's installer puts in the environment, the one the shader cook finds slangc by at run time
# (FindShaderTool), so a newer SDK needs no edit; a -D or CMakeUserPresets.json names another. The normal variable hides the cache entry for
# every scope below this one, the game's included
set(VULKAN_SDK "" CACHE PATH "Vulkan SDK folder; empty: the VULKAN_SDK environment variable")
if(NOT VULKAN_SDK AND DEFINED ENV{VULKAN_SDK})
    file(TO_CMAKE_PATH "$ENV{VULKAN_SDK}" VULKAN_SDK)
endif()
if(ENGINE_WITH_VULKAN)
    add_subdirectory(${BAGI_ENGINE_DIR}/src/Modules/Vulkan)
endif()
if(ENGINE_WITH_SDL_GPU)
    add_subdirectory(${BAGI_ENGINE_DIR}/src/Modules/SdlGpu)
endif()
if(ENGINE_WITH_WEBGL)
    add_subdirectory(${BAGI_ENGINE_DIR}/src/Modules/WebGl)
endif()
if(ENGINE_WITH_WEBGPU)
    add_subdirectory(${BAGI_ENGINE_DIR}/src/Modules/WebGpu)
endif()

# App infrastructure (IApp, AppManager). Concrete apps live outside the engine and register through it.
add_subdirectory(${BAGI_ENGINE_DIR}/src/Modules/Apps)

# The Luau binding of BECore/Scripting and ScriptComponent; be_link_engine() links it into every executable
add_subdirectory(${BAGI_ENGINE_DIR}/src/Modules/LuauHost)

# Rooms of an online game by code: protocol, room logic, hub (pure code over Apps' ISeatedGame; no sockets yet)
add_subdirectory(${BAGI_ENGINE_DIR}/src/Modules/Rooms)

# The client of the rooms: the protocol client and the transports under it. Unconditional, unlike RoomServer: the web build has the browser's
# transport (it links RemoteControlModule by itself when the sockets are built)
add_subdirectory(${BAGI_ENGINE_DIR}/src/Modules/RoomClient)

# The Rooms hub on the network, and the store of the records a server keeps. The hub needs the sockets of RemoteControl, which the web build does
# not have, so both exist only with them (Rooms stays unconditional: the browser's RoomClient speaks its protocol)
if(ENGINE_WITH_REMOTE_CONTROL)
    add_subdirectory(${BAGI_ENGINE_DIR}/src/Modules/RoomStore)
    add_subdirectory(${BAGI_ENGINE_DIR}/src/Modules/RoomServer)
endif()

# The host of the vendored RmlUi: the interfaces over the engine and the scene component (only with ENGINE_UI_RMLUI)
if(ENGINE_UI_RMLUI)
    add_subdirectory(${BAGI_ENGINE_DIR}/src/Modules/RmlUiHost)
endif()

# Application loop, widgets and the editor UI. Linked into every game executable.
add_subdirectory(${BAGI_ENGINE_DIR}/src)

# The cook of the textures and its program; it needs the Basis Universal encoder, which only a desktop builds
if(NOT ENGINE_TARGET_WEB AND NOT ENGINE_TARGET_MOBILE)
    add_subdirectory(${BAGI_ENGINE_DIR}/src/Modules/TextureCook)
    add_subdirectory(${BAGI_ENGINE_DIR}/tools/textures)
endif()

# The content migration as a program of a checkout; the web and a phone have no checkout to migrate
if(NOT ENGINE_TARGET_WEB AND NOT ENGINE_TARGET_MOBILE)
    add_subdirectory(${BAGI_ENGINE_DIR}/tools/migrate)
endif()

# =============================================================================
# Game executables
# =============================================================================
# Debugger visualizers (.natvis) from tools/natvis/ (EASTL, etc.)
set(BAGI_NATVIS_FILES "")
if(MSVC)
    file(GLOB BAGI_NATVIS_FILES "${BAGI_ENGINE_DIR}/tools/natvis/*.natvis")
    if(BAGI_NATVIS_FILES)
        # Copy to user Visualizers folder so natvis works with "Open Folder" and any generator
        option(ENGINE_INSTALL_NATVIS "Copy .natvis to Visual Studio Visualizers folder (recommended)" ON)
        if(ENGINE_INSTALL_NATVIS AND WIN32)
            set(_vis_dirs "")
            if(DEFINED ENV{USERPROFILE})
                list(APPEND _vis_dirs "$ENV{USERPROFILE}/Documents/Visual Studio 2022/Visualizers")
                list(APPEND _vis_dirs "$ENV{USERPROFILE}/Documents/Visual Studio 2019/Visualizers")
            endif()
            foreach(_dir ${_vis_dirs})
                if(EXISTS "${_dir}")
                    file(COPY ${BAGI_NATVIS_FILES} DESTINATION "${_dir}")
                    message(STATUS "Natvis: copied to ${_dir}")
                    break()
                endif()
            endforeach()
            unset(_vis_dirs)
        endif()
    endif()
endif()

# Vendored Vulkan loader (macOS dylib, Windows dll)
set(VULKAN_LOADER_ROOT "${BAGI_ENGINE_DIR}/external/Vulkan-Loader")

# be_deploy_vulkan_loader(<target> [<out variable>])
# Copies the Vulkan loader (vulkan-1.dll / libvulkan.1.dylib) next to an executable that links VulkanModule (or points SDL's Vulkan driver at it): on Windows the one of
# VULKAN_SDK/Bin first, else the vendored one; Linux uses the system's. The out variable gets the path of the copied file, or nothing.
function(be_deploy_vulkan_loader TARGET_NAME)
    set(_LOADER "")
    if(ENGINE_WITH_VULKAN)
        if(WIN32)
            if(VULKAN_SDK AND EXISTS "${VULKAN_SDK}/Bin/vulkan-1.dll")
                set(_LOADER "${VULKAN_SDK}/Bin/vulkan-1.dll")
            elseif(EXISTS "${VULKAN_LOADER_ROOT}/Windows/Bin/vulkan-1.dll")
                set(_LOADER "${VULKAN_LOADER_ROOT}/Windows/Bin/vulkan-1.dll")
            endif()
        elseif(APPLE AND EXISTS "${VULKAN_LOADER_ROOT}/macOS/lib/libvulkan.1.dylib")
            set(_LOADER "${VULKAN_LOADER_ROOT}/macOS/lib/libvulkan.1.dylib")
        endif()
    endif()
    if(_LOADER)
        add_custom_command(TARGET ${TARGET_NAME} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${_LOADER}"
            $<TARGET_FILE_DIR:${TARGET_NAME}>
        )
    endif()
    if(ARGC GREATER 1)
        set(${ARGV1} "${_LOADER}" PARENT_SCOPE)
    endif()
endfunction()

# be_link_content_roots(<target> ENGINE <dir> [APP <dir>] [CONTROL_SERVER])
# The absolute content roots of a desktop executable, in the one source that may name this checkout: a generated file of a tiny
# static library <target>ContentRoots (no PCH, no forced include, so its compile costs nothing) that defines
# BagiContentRoots::kEngine / kApp, read by src/main.cpp and tests/Common/EngineEnvironment.cpp. They used to be -D defines
# on every source of the target, which made every object's cache key depend on the checkout path (cmake/BagiCompilerCache.cmake).
# The same file defines BagiAppTraits::kControlServer, what the app declared: true with CONTROL_SERVER, and in a Debug build or a
# multi-config generator whatever the app said (only a single-config release build can refuse the control server, be_target_serves_control).
function(be_link_content_roots TARGET_NAME)
    cmake_parse_arguments(ARG "CONTROL_SERVER" "ENGINE;APP" "" ${ARGN})
    set(ROOTS_TARGET ${TARGET_NAME}ContentRoots)
    set(ROOTS_SOURCE "${CMAKE_CURRENT_BINARY_DIR}/${ROOTS_TARGET}.cpp")
    set(ROOTS_DECLARATIONS "extern const char* const kEngine;\n")
    set(ROOTS_DEFINITIONS "const char* const kEngine = R\"BagiRoot(${ARG_ENGINE})BagiRoot\";\n")
    if(ARG_APP)
        string(APPEND ROOTS_DECLARATIONS "extern const char* const kApp;\n")
        string(APPEND ROOTS_DEFINITIONS "const char* const kApp = R\"BagiRoot(${ARG_APP})BagiRoot\";\n")
    endif()
    if(ARG_CONTROL_SERVER OR CMAKE_CONFIGURATION_TYPES)
        set(CONTROL_SERVER_VALUE "true")
    else()
        set(CONTROL_SERVER_VALUE "$<IF:$<CONFIG:Debug>,true,false>")
    endif()
    # file(GENERATE) leaves the file alone when its content is the same, so a reconfigure does not rebuild it
    file(GENERATE OUTPUT "${ROOTS_SOURCE}" CONTENT
"// Generated by be_link_content_roots (cmake/BagiEngine.cmake): the content roots and the declarations of ${TARGET_NAME}.
namespace BagiContentRoots {
${ROOTS_DECLARATIONS}${ROOTS_DEFINITIONS}}  // namespace BagiContentRoots

namespace BagiAppTraits {
extern const bool kControlServer;
const bool kControlServer = ${CONTROL_SERVER_VALUE};
}  // namespace BagiAppTraits
")
    add_library(${ROOTS_TARGET} STATIC "${ROOTS_SOURCE}")
    set_target_properties(${ROOTS_TARGET} PROPERTIES FOLDER "Generated")
    target_link_libraries(${TARGET_NAME} PRIVATE ${ROOTS_TARGET})
endfunction()

# be_link_telemetry_receiver(<target>)
# Where the app sends its telemetry and the write-only key it posts with, from the cache variables BAGI_TELEMETRY_URL_<target> and
# BAGI_TELEMETRY_KEY_<target> (each taken from the environment variable of its name by the configure that first makes it), in a
# generated source of its own that defines BagiTelemetry::kUrl / kKey for src/main.cpp. A web build never gets the key: anyone can
# read a page's files. No message prints a value. A desktop build with an address also keeps its symbols on this machine
# (cmake/BagiTelemetrySymbols.cmake); a page's are kept when it is packaged (tools/web/package.py).
function(be_link_telemetry_receiver TARGET_NAME)
    set(BAGI_TELEMETRY_URL_${TARGET_NAME} "$ENV{BAGI_TELEMETRY_URL_${TARGET_NAME}}" CACHE STRING "Where ${TARGET_NAME} sends its telemetry; empty: nowhere")
    set(BAGI_TELEMETRY_KEY_${TARGET_NAME} "$ENV{BAGI_TELEMETRY_KEY_${TARGET_NAME}}" CACHE STRING "The write-only key of the telemetry receiver of ${TARGET_NAME}")
    set(URL "${BAGI_TELEMETRY_URL_${TARGET_NAME}}")
    set(KEY "")
    if(NOT ENGINE_TARGET_WEB)
        set(KEY "${BAGI_TELEMETRY_KEY_${TARGET_NAME}}")
    endif()
    foreach(PART URL KEY)
        if(NOT "${${PART}}" STREQUAL "" AND (NOT "${${PART}}" MATCHES "^[!-~]+$" OR "${${PART}}" MATCHES "[\"\\]"))
            message(FATAL_ERROR "BAGI_TELEMETRY_${PART}_${TARGET_NAME} holds a quote, a backslash, a blank or a character that is not printable ASCII")
        endif()
    endforeach()

    set(RECEIVER_TARGET ${TARGET_NAME}TelemetryReceiver)
    set(RECEIVER_SOURCE "${CMAKE_CURRENT_BINARY_DIR}/${RECEIVER_TARGET}.cpp")
    # file(CONFIGURE) takes the values as they are (no generator expression) and writes only when the content changes
    file(CONFIGURE OUTPUT "${RECEIVER_SOURCE}" @ONLY CONTENT
"// Generated by be_link_telemetry_receiver (cmake/BagiEngine.cmake) for ${TARGET_NAME}.
namespace BagiTelemetry {
extern const char* const kUrl;
extern const char* const kKey;
const char* const kUrl = \"@URL@\";
const char* const kKey = \"@KEY@\";
}  // namespace BagiTelemetry
")
    add_library(${RECEIVER_TARGET} STATIC "${RECEIVER_SOURCE}")
    set_target_properties(${RECEIVER_TARGET} PROPERTIES FOLDER "Generated")
    target_link_libraries(${TARGET_NAME} PRIVATE ${RECEIVER_TARGET})

    if(URL STREQUAL "" OR ENGINE_TARGET_WEB OR ENGINE_TARGET_ANDROID)
        return()
    endif()
    # A Windows stack is bare addresses, read by the .pdb alone; /OPT: keeps what /DEBUG would turn off
    if(MSVC)
        target_link_options(${TARGET_NAME} PRIVATE /DEBUG /OPT:REF /OPT:ICF)
    endif()
    add_custom_command(TARGET ${TARGET_NAME} POST_BUILD
        COMMAND ${CMAKE_COMMAND} "-DPYTHON=${Python3_EXECUTABLE}" "-DTOOL=${BAGI_ENGINE_DIR}/tools/telemetry/telemetry.py"
                "-DBINARY=$<TARGET_FILE:${TARGET_NAME}>" "-DTARGET_NAME=${TARGET_NAME}" -P "${BAGI_ENGINE_DIR}/cmake/BagiTelemetrySymbols.cmake"
        VERBATIM)
endfunction()

# be_target_serves_control(<target> <var>)
# Sets <var> to TRUE when a build of the app executable <target> serves the control API, the rule of BagiAppTraits::kControlServer and of
# main.cpp: the target declared CONTROL_SERVER, or the build is Debug, has the editor or uses a multi-config generator (whose one generated
# source cannot tell the configurations apart). A test that starts the executable with --control is registered only when it is TRUE;
# the call comes after be_add_app_executable.
function(be_target_serves_control TARGET_NAME OUT_VAR)
    get_target_property(_DECLARED ${TARGET_NAME} BAGI_CONTROL_SERVER)
    if(_DECLARED OR CMAKE_BUILD_TYPE STREQUAL "Debug" OR BE_EDITOR_ENABLED OR CMAKE_CONFIGURATION_TYPES)
        set(${OUT_VAR} TRUE PARENT_SCOPE)
    else()
        set(${OUT_VAR} FALSE PARENT_SCOPE)
    endif()
endfunction()

# be_add_app_executable(<Name> [CONTROL_SERVER] [VERSION <x.y.z>] [APP_ROOT <dir>] [NOTICES <file>] [SOURCES <files>...] [MODULES <targets>...])
# Executable for one app: the engine's main.cpp, the engine runtime (WHOLE_ARCHIVE) and the app's modules
# (WHOLE_ARCHIVE too, otherwise their IApp/IComponent registrations are dropped by the linker).
# APP_ROOT (default: current dir) is the app's content root with config/ and assets/ on top of the engine's. On the desktop the
# roots reach main.cpp through be_link_content_roots; on the web they are virtual paths (-D defines, cmake/BagiWeb.cmake).
# NOTICES (default <APP_ROOT>/THIRD_PARTY_NOTICES.md when it exists): the app's own table for the third-party notices file (cmake/BagiNotices.cmake).
# CONTROL_SERVER: the app serves the control API (--control, --mcp) also in a release build, as a tool does; without it a release build refuses
# them (Application::SetControlServerAllowed, BagiAppTraits::kControlServer). The target property BAGI_CONTROL_SERVER holds the declaration.
# VERSION (x.y.z, default the engine's): the version of the app, in the export manifest, in the version resource of a Windows executable
# (cmake/BagiWindowsResource.cmake) and in the macOS app that tools/export makes of it. An APP_ROOT with changelog/version.txt gives the
# version itself (VERSION is then an error) and registers the test <Name>ChangelogCheck. An APP_ROOT with mcp/guide/ or assets/mcp/app.json
# registers the test <Name>McpGuideCheck (tools/control/export_app_guide.py).
function(be_add_app_executable NAME)
    cmake_parse_arguments(ARG "CONTROL_SERVER" "APP_ROOT;NOTICES;VERSION" "SOURCES;MODULES" ${ARGN})
    if(NOT ARG_APP_ROOT)
        set(ARG_APP_ROOT ${CMAKE_CURRENT_SOURCE_DIR})
    endif()
    get_filename_component(_APP_ROOT_ABSOLUTE "${ARG_APP_ROOT}" ABSOLUTE)
    be_app_changelog_version("${_APP_ROOT_ABSOLUTE}" _CHANGELOG_VERSION)
    if(_CHANGELOG_VERSION)
        if(ARG_VERSION)
            message(FATAL_ERROR "be_add_app_executable(${NAME}): VERSION and ${_APP_ROOT_ABSOLUTE}/changelog/version.txt both name a version")
        endif()
        set(ARG_VERSION "${_CHANGELOG_VERSION}")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_APP_ROOT_ABSOLUTE}/changelog/version.txt")
    elseif(NOT ARG_VERSION)
        set(ARG_VERSION "${BAGI_ENGINE_VERSION}")
    elseif(NOT ARG_VERSION MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+$")
        message(FATAL_ERROR "be_add_app_executable(${NAME}): VERSION '${ARG_VERSION}' is not x.y.z")
    endif()

    set(ENGINE_MAIN ${BAGI_ENGINE_DIR}/src/main.cpp)

    # Android: the game is a shared library that SDL's Java activity loads (cmake/BagiAndroid.cmake).
    # Windows: a WIN32 executable (no console window)
    if(ENGINE_TARGET_ANDROID)
        add_library(${NAME} SHARED ${ENGINE_MAIN} ${ARG_SOURCES})
    elseif(WIN32)
        add_executable(${NAME} WIN32 ${ENGINE_MAIN} ${ARG_SOURCES})
    else()
        add_executable(${NAME} ${ENGINE_MAIN} ${ARG_SOURCES})
    endif()

    target_include_directories(${NAME} PRIVATE ${BAGI_ENGINE_DIR}/src ${CMAKE_BINARY_DIR})
    set_target_properties(${NAME} PROPERTIES BAGI_CONTROL_SERVER "${ARG_CONTROL_SERVER}")

    # REUSE_FROM reuses the PCH of BECoreModule without recompiling it
    target_precompile_headers(${NAME} REUSE_FROM BECoreModule)
    be_force_include_pch(${NAME})

    be_link_engine(${NAME} WITH_RUNTIME)
    be_link_telemetry_receiver(${NAME})
    foreach(MODULE ${ARG_MODULES})
        target_link_libraries(${NAME} PRIVATE $<LINK_LIBRARY:WHOLE_ARCHIVE,${MODULE}>)
    endforeach()

    target_compile_definitions(${NAME} PRIVATE
        IMGUI_VULKAN_AVAILABLE=1
        REFLECTION_GENERATED=1
    )
    if(ENGINE_TARGET_WEB)
        # An HTML page with the content as a preloaded package; the roots are virtual paths (cmake/BagiWeb.cmake)
        be_web_configure_target(${NAME} APP_ROOT ${ARG_APP_ROOT})
    elseif(ENGINE_TARGET_ANDROID)
        # The content goes into the APK (tools/mobile/android_apk.py), so nothing names the checkout; the cook needs the host to run the game
    else()
        set(_CONTROL_SERVER_ARG "")
        if(ARG_CONTROL_SERVER)
            set(_CONTROL_SERVER_ARG CONTROL_SERVER)
        endif()
        be_link_content_roots(${NAME} ENGINE "${BAGI_ENGINE_DIR}" APP "${ARG_APP_ROOT}" ${_CONTROL_SERVER_ARG})
        if(WIN32)
            be_add_windows_resource(${NAME} VERSION "${ARG_VERSION}" APP_ROOT "${ARG_APP_ROOT}")
        endif()

        # <Name>Cook: the release content of this executable, cooked and verified by the executable itself (the layout hash is the one of
        # the types linked into it: src/Modules/BECore/Cook/CLAUDE.md). Not in ALL, so no developer preset runs it. The web page takes
        # the result through ENGINE_WEB_COOKED_DIR of a desktop build with the same type set
        add_custom_target(${NAME}Cook
            COMMAND ${NAME} --cook=${CMAKE_BINARY_DIR}/cooked/${NAME} --cook-verify
            DEPENDS ${NAME}
            COMMENT "Cooking the content of ${NAME} into ${CMAKE_BINARY_DIR}/cooked/${NAME}"
            USES_TERMINAL)
        set_target_properties(${NAME}Cook PROPERTIES FOLDER "Generated")
    endif()

    be_deploy_runtime_libs(${NAME})

    # The licence notices of the release: the engine's table plus the app's own (default <APP_ROOT>/THIRD_PARTY_NOTICES.md)
    be_app_notices_table(_APP_NOTICES "${ARG_APP_ROOT}" "${ARG_NOTICES}")
    set(_NOTICES_ARGS "")
    if(_APP_NOTICES)
        set(_NOTICES_ARGS APP_NOTICES "${_APP_NOTICES}")
    endif()
    be_add_third_party_notices(${NAME} ${_NOTICES_ARGS})
    be_add_notices_test(${NAME} "${_APP_NOTICES}")
    if(ENGINE_BUILD_TESTS AND Python3_FOUND)
        if(_CHANGELOG_VERSION)
            add_test(NAME ${NAME}ChangelogCheck COMMAND ${Python3_EXECUTABLE} ${BAGI_ENGINE_DIR}/tools/changelog/changelog.py
                check --root "${_APP_ROOT_ABSOLUTE}")
            set_tests_properties(${NAME}ChangelogCheck PROPERTIES TIMEOUT 60 LABELS smoke)
        endif()

        # The app's own guide for the editor's MCP server; an export whose sources are gone is checked too
        if(IS_DIRECTORY "${_APP_ROOT_ABSOLUTE}/mcp/guide" OR EXISTS "${_APP_ROOT_ABSOLUTE}/assets/mcp/app.json")
            add_test(NAME ${NAME}McpGuideCheck COMMAND ${Python3_EXECUTABLE} ${BAGI_ENGINE_DIR}/tools/control/export_app_guide.py
                --root "${_APP_ROOT_ABSOLUTE}" --check)
            set_tests_properties(${NAME}McpGuideCheck PROPERTIES TIMEOUT 60 LABELS smoke)
        endif()

        # A build that refuses --control and --mcp (be_target_serves_control) has no control smoke: this one checks the refusal instead
        be_target_serves_control(${NAME} _SERVES_CONTROL)
        if(NOT ENGINE_TARGET_WEB AND NOT ENGINE_TARGET_MOBILE AND ENGINE_WITH_REMOTE_CONTROL AND NOT _SERVES_CONTROL)
            add_test(NAME ${NAME}ControlRefused COMMAND ${Python3_EXECUTABLE} ${BAGI_ENGINE_DIR}/tools/control/tests/control_refused_smoke.py
                --exe $<TARGET_FILE:${NAME}>)
            # No lock: the program stops before it listens on anything
            set_tests_properties(${NAME}ControlRefused PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT ${BE_APP_TEST_TIMEOUT} LABELS smoke)
        endif()

        # --check-model is a mode of a desktop build only. The script globs when it runs, so a model added later needs no configure
        if(NOT ENGINE_TARGET_WEB AND NOT ENGINE_TARGET_MOBILE)
            add_test(NAME ${NAME}ModelCheck COMMAND ${Python3_EXECUTABLE} ${BAGI_ENGINE_DIR}/CI/scripts/check_models.py
                --exe $<TARGET_FILE:${NAME}> --root ${BAGI_ENGINE_DIR} --root ${ARG_APP_ROOT})
            set_tests_properties(${NAME}ModelCheck PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT ${BE_APP_TEST_TIMEOUT} LABELS smoke)
        endif()
    endif()

    be_deploy_vulkan_loader(${NAME} _EXPORT_VULKAN_LOADER)
    if(APPLE)
        set_target_properties(${NAME} PROPERTIES
            BUILD_RPATH "@executable_path"
            INSTALL_RPATH "@executable_path"
        )
    endif()

    if(ENGINE_TARGET_ANDROID)
        be_third_party_notices_file(_ANDROID_NOTICES ${NAME})
        be_android_configure_target(${NAME} APP_ROOT "${ARG_APP_ROOT}" NOTICES_FILE "${_ANDROID_NOTICES}")
    else()
        be_add_export_manifest(${NAME} APP_ROOT "${ARG_APP_ROOT}" VERSION "${ARG_VERSION}" VULKAN_LOADER "${_EXPORT_VULKAN_LOADER}")
    endif()

    if(MSVC AND BAGI_NATVIS_FILES)
        set_property(TARGET ${NAME} PROPERTY VS_DEBUGGER_VISUALIZER_FILE "${BAGI_NATVIS_FILES}")
    endif()
endfunction()

# =============================================================================
# Game tests
# =============================================================================
# BagiEngineTestSupport: main(), the engine environment and the assert bridge shared by every gtest executable
if(ENGINE_BUILD_TESTS OR ENGINE_WEB_GL_TESTS OR ENGINE_WEB_GPU_TESTS)
    add_subdirectory(${BAGI_ENGINE_DIR}/tests/Common)
endif()

if(ENGINE_BUILD_TESTS)
    include(GoogleTest)

    # The .claude/settings.json of the top-level checkout against the engine's SessionStart hook, registered here so that a game
    # has the check too. extended: a game that takes a new engine fails the full run, not the everyday one, until it copies the entry.
    if(Python3_FOUND)
        add_test(NAME BagiSessionHookCheck
            COMMAND ${Python3_EXECUTABLE} ${BAGI_ENGINE_DIR}/CI/scripts/check_session_hook.py --root ${CMAKE_SOURCE_DIR})
        set_tests_properties(BagiSessionHookCheck PROPERTIES SKIP_RETURN_CODE 77 LABELS extended)
    endif()

    # The helpers below label their entries: unit (the gtest cases), smoke (the control smoke test), scenario (the scenario
    # files and their QA replays). The test presets select by label (.claude/rules/build-project.md, "Tests"): the default one
    # leaves out extended, the label of an entry that only the full run (<preset>-all) needs; a game marks its own entry so in
    # set_tests_properties.

    # be_add_app_tests(<Name> SOURCES <files>... [LINK <targets>...] [WHOLE_ARCHIVE <targets>...] [SHARDS <n>] [PROPERTIES <name> <value>...])
    # gtest executable on top of BagiEngineTestSupport, registered with ctest as SHARDS (default ENGINE_TEST_SHARDS) entries
    # <Name>.Shard<k>: gtest's own sharding (GTEST_TOTAL_SHARDS / GTEST_SHARD_INDEX in the entry's environment) deals the
    # cases out by index, so the cases of one slow suite land in different shards and a shard is a few seconds. Starting the engine
    # environment costs more CPU than most cases, so cases share a process and a case leaves no state for the next one
    # (.claude/rules/tests-module.md, "Rules"). A failing shard prints its gtest output: the failed cases are listed at its end,
    # a crash or a timeout ends on the [ RUN ] line of the case that was running. ENGINE_TESTS_PER_CASE=ON registers one entry per
    # case instead (gtest_discover_tests, listed when ctest starts). PROPERTIES are ctest properties of every entry in both forms; each
    # value is one list item, and ENVIRONMENT is taken by the shards (use ENVIRONMENT_MODIFICATION).
    # Tests run in the top build folder (inside the repository, so
    # FileSystem finds config/ by walking up from it), the folder the compiler runs in: with a ccache base_dir
    # (cmake/BagiCompilerCache.cmake) __FILE__ is relative to it, and the tests that read the source tree through
    # __FILE__ find it from there and from nowhere else. WORKING_DIRECTORY also decides where (per case)
    # cmake_test_discovery_*.json is written: the build folder, never the source tree.
    # The test presets run ctest in parallel (execution.jobs of test-base in CMakePresets.json), so a test case
    # runs beside others, in other processes: it may share read-only inputs (config/, the
    # source tree) and nothing it writes. Temp folders and files get a per-process tag from
    # tests/Common/TempPath.h (TestTempDirectory: test name and tag; TestTempPath: a stem and the tag; the
    # RmlUi-only RmlUiHostTest still names its folder after the test alone), servers bind port 0, nothing is
    # awaited by a fixed sleep, and no test reads the engine.log of the working directory (every process
    # truncates it). A test that cannot keep to this gets RUN_SERIAL (alone in the run) or a RESOURCE_LOCK
    # (not beside the tests with the same lock) in set_tests_properties; none of the engine's gtest cases
    # needs either.
    function(be_add_app_tests NAME)
        cmake_parse_arguments(ARG "" "SHARDS" "SOURCES;LINK;WHOLE_ARCHIVE;PROPERTIES" ${ARGN})
        if(NOT DEFINED ARG_SHARDS)
            set(ARG_SHARDS ${ENGINE_TEST_SHARDS})
        elseif(NOT ARG_SHARDS MATCHES "^[1-9][0-9]*$")
            message(FATAL_ERROR "be_add_app_tests(${NAME}): SHARDS must be a positive integer, not '${ARG_SHARDS}'")
        endif()

        add_executable(${NAME} ${ARG_SOURCES})
        source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}" PREFIX "Tests" FILES ${ARG_SOURCES})
        set_target_properties(${NAME} PROPERTIES FOLDER "Tests")

        # Reuse the PCH of BagiTestPch (tests/Common/CMakeLists.txt): the engine's PCH and gtest; test sources include engine headers that rely on it
        target_precompile_headers(${NAME} REUSE_FROM BagiTestPch)
        be_force_include_pch(${NAME})

        # IMGUI_VULKAN_AVAILABLE must match BECoreModule, otherwise the reused PCH is rejected.
        # REFLECTION_GENERATED enables the generated reflection code (<Generated/*.gen.hpp>).
        target_compile_definitions(${NAME} PRIVATE IMGUI_VULKAN_AVAILABLE=1 REFLECTION_GENERATED=1)

        # ${CMAKE_BINARY_DIR} for <Generated/*.gen.hpp>, the calling directory for <Folder/...Test.h>
        target_include_directories(${NAME} PRIVATE ${CMAKE_BINARY_DIR} ${CMAKE_CURRENT_SOURCE_DIR})

        be_link_engine(${NAME})
        target_link_libraries(${NAME} PRIVATE BagiEngineTestSupport SDLModule AppsModule ${ARG_LINK})
        # Modules whose components must be creatable by name from a scene file (the registration is a static initializer that a plain link drops
        # when no test names the class), the way be_add_app_executable links the game's modules
        foreach(MODULE ${ARG_WHOLE_ARCHIVE})
            target_link_libraries(${NAME} PRIVATE $<LINK_LIBRARY:WHOLE_ARCHIVE,${MODULE}>)
        endforeach()

        if(APPLE)
            # libvulkan is copied next to the executables; libSDL3 is not: the executable reaches it through the rpath
            # into the SDL build folder (build/<preset>/external/SDL)
            set_target_properties(${NAME} PROPERTIES
                BUILD_RPATH "@executable_path"
                INSTALL_RPATH "@executable_path"
            )
        endif()

        be_deploy_runtime_libs(${NAME})

        if(ENGINE_TESTS_PER_CASE)
            gtest_discover_tests(${NAME} DISCOVERY_MODE PRE_TEST WORKING_DIRECTORY "${CMAKE_BINARY_DIR}" PROPERTIES LABELS unit ${ARG_PROPERTIES})
            return()
        endif()
        # A hung case stops its whole shard, not one entry: the limit ends it with the output that names the case. It is far
        # above a shard's run under the sanitizers on a loaded machine, and above the one shard that holds a whole GPU executable.
        set(shardTimeoutSeconds 1800)
        math(EXPR lastShard "${ARG_SHARDS} - 1")
        foreach(shard RANGE ${lastShard})
            add_test(NAME ${NAME}.Shard${shard} COMMAND ${NAME} WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
            set_tests_properties(${NAME}.Shard${shard} PROPERTIES
                ENVIRONMENT "GTEST_TOTAL_SHARDS=${ARG_SHARDS};GTEST_SHARD_INDEX=${shard}"
                TIMEOUT ${shardTimeoutSeconds}
                LABELS unit
                ${ARG_PROPERTIES}
            )
        endforeach()
    endfunction()

    # be_add_app_control_tests(<ExeTarget> [SCRIPT <file>] [NAME_SUFFIX <suffix>] [TIMEOUT <seconds>] [ARGS <arg>...])
    # ctest entry <ExeTarget>ControlSmoke: starts the game executable with the control API on a free port and plays a
    # short scenario over WebSocket, once on the real clock and once with --manual-clock (the default is the game-neutral
    # smoke tools/control/tests/smoke.py: the common methods, no game rules; a game with rules passes its own SCRIPT with
    # the same arguments, which imports the helpers of smoke.py). Nothing is registered for a build that refuses the control API
    # (be_target_serves_control). Call it from the game's CMakeLists, not from the engine's tests/, so that no
    # engine CMake names a game. It needs Python 3 and does not build the executable (a missing one is a skip). The
    # script runs the game --headless (no window; a SCRIPT has to do the same if it does not want one). It exits with 77
    # for "skipped". The test environment has BAGI_ENGINE_DIR (the engine checkout), so that a game's SCRIPT can import
    # the helpers of tools/control/tests/smoke.py.
    # The smoke test runs beside the unit tests of the parallel ctest run: it takes a free port by itself (a port
    # that is taken in the moment between the probe and the bind makes smoke.py retry once on a new one) and
    # touches no file the unit tests use. The RESOURCE_LOCK only keeps two smoke tests of one ctest run apart;
    # it is not RUN_SERIAL, which would stop every other test while it runs. The default TIMEOUT is BE_APP_TEST_TIMEOUT, above
    # a slow passing run plus one hung step: a stuck game is cut off by the limit of that step, which reports why.
    # A script too long for one entry is registered once per part: NAME_SUFFIX makes the entry
    # <ExeTarget>ControlSmoke.<suffix>, ARGS go to the script after --exe, TIMEOUT (seconds) replaces the default.
    function(be_add_app_control_tests EXE_TARGET)
        cmake_parse_arguments(ARG "" "SCRIPT;NAME_SUFFIX;TIMEOUT" "ARGS" ${ARGN})
        if(NOT ARG_SCRIPT)
            set(ARG_SCRIPT ${BAGI_ENGINE_DIR}/tools/control/tests/smoke.py)
        endif()
        if(NOT ARG_TIMEOUT)
            set(ARG_TIMEOUT ${BE_APP_TEST_TIMEOUT})
        endif()
        if(NOT Python3_FOUND)
            message(WARNING "be_add_app_control_tests(${EXE_TARGET}): Python3 not found, the control smoke test is not registered")
            return()
        endif()
        be_target_serves_control(${EXE_TARGET} _SERVES_CONTROL)
        if(NOT _SERVES_CONTROL)
            message(STATUS "be_add_app_control_tests(${EXE_TARGET}): this build refuses the control API, no control smoke test (${EXE_TARGET}ControlRefused checks the refusal)")
            return()
        endif()

        set(TEST_NAME ${EXE_TARGET}ControlSmoke)
        if(ARG_NAME_SUFFIX)
            string(APPEND TEST_NAME ".${ARG_NAME_SUFFIX}")
        endif()
        add_test(NAME ${TEST_NAME} COMMAND ${Python3_EXECUTABLE} ${ARG_SCRIPT} --exe $<TARGET_FILE:${EXE_TARGET}> ${ARG_ARGS})
        set_tests_properties(${TEST_NAME} PROPERTIES
            SKIP_RETURN_CODE 77
            TIMEOUT ${ARG_TIMEOUT}
            RESOURCE_LOCK bagi_control_smoke
            ENVIRONMENT "BAGI_ENGINE_DIR=${BAGI_ENGINE_DIR}"
            LABELS smoke
        )
    endfunction()

    # be_add_app_cook_test(<ExeTarget>)
    # ctest entry <ExeTarget>CookVerify: the executable cooks the content of its own roots into a folder of its own under the build
    # folder and reads the result back against the XML (--cook-verify), so a config of the game that the cook cannot read, or reads
    # differently from the XML, fails here and not on the release machine (src/Modules/BECore/Cook/CLAUDE.md). The test needs the types
    # of the executable and nothing of a window, a GPU or a port: no RESOURCE_LOCK. Call it from the game's CMakeLists, never from the
    # engine's tests/. A missing executable is a skip: the script prints the line SKIP_REGULAR_EXPRESSION matches (cmake -P cannot
    # return 77, the code the siblings skip with)
    function(be_add_app_cook_test EXE_TARGET)
        set(TEST_NAME ${EXE_TARGET}CookVerify)
        add_test(NAME ${TEST_NAME}
            COMMAND ${CMAKE_COMMAND}
                -DEXE=$<TARGET_FILE:${EXE_TARGET}>
                -DOUT=${CMAKE_BINARY_DIR}/cook-verify/${EXE_TARGET}
                -P ${BAGI_ENGINE_DIR}/cmake/BagiCookVerify.cmake)
        set_tests_properties(${TEST_NAME} PROPERTIES
            SKIP_REGULAR_EXPRESSION "BagiCookVerify: skipped"
            TIMEOUT ${BE_APP_TEST_TIMEOUT}
            LABELS smoke
        )
    endfunction()

    # be_add_app_tables_check(NAME <ctest name> MANIFEST <file> OUT_DIR <dir> [CSV_DIR <dir> SCHEMA <file>])
    # ctest entry <NAME>: tools/tables/tables.py check, which holds that every config the manifest names is the file its generator
    # wrote (tools/tables/CLAUDE.md), so a hand edit of a generated config fails here and names the file. With CSV_DIR and SCHEMA
    # (both or neither: the stale check needs the schema) it also imports the sheets in memory and fails when a config is not what they
    # give now, so a sheet changed without a re-import is caught; a game commits its schema file (tools/schema/export_schema.py). It
    # reads files only and starts no process of the game: no RESOURCE_LOCK, no label (cheap, so in the everyday run). A relative
    # MANIFEST, OUT_DIR, CSV_DIR or SCHEMA is taken from the calling CMakeLists. Call it from the game's CMakeLists, as the control tests.
    function(be_add_app_tables_check)
        cmake_parse_arguments(ARG "" "NAME;MANIFEST;OUT_DIR;CSV_DIR;SCHEMA" "" ${ARGN})
        foreach(required NAME MANIFEST OUT_DIR)
            if(NOT ARG_${required})
                message(FATAL_ERROR "be_add_app_tables_check: ${required} is required")
            endif()
        endforeach()
        if(ARG_CSV_DIR AND NOT ARG_SCHEMA)
            message(FATAL_ERROR "be_add_app_tables_check(${ARG_NAME}): CSV_DIR needs SCHEMA (the stale check imports the sheets)")
        endif()
        if(ARG_SCHEMA AND NOT ARG_CSV_DIR)
            message(FATAL_ERROR "be_add_app_tables_check(${ARG_NAME}): SCHEMA needs CSV_DIR (the stale check reads the sheets)")
        endif()
        if(NOT Python3_FOUND)
            message(WARNING "be_add_app_tables_check(${ARG_NAME}): Python3 not found, the tables check is not registered")
            return()
        endif()

        cmake_path(ABSOLUTE_PATH ARG_MANIFEST BASE_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} NORMALIZE OUTPUT_VARIABLE TABLES_MANIFEST)
        cmake_path(ABSOLUTE_PATH ARG_OUT_DIR BASE_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} NORMALIZE OUTPUT_VARIABLE TABLES_OUT_DIR)
        set(TABLES_STALE_ARGS)
        if(ARG_CSV_DIR)
            cmake_path(ABSOLUTE_PATH ARG_CSV_DIR BASE_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} NORMALIZE OUTPUT_VARIABLE TABLES_CSV_DIR)
            cmake_path(ABSOLUTE_PATH ARG_SCHEMA BASE_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} NORMALIZE OUTPUT_VARIABLE TABLES_SCHEMA)
            set(TABLES_STALE_ARGS --csv-dir ${TABLES_CSV_DIR} --schema ${TABLES_SCHEMA})
        endif()
        add_test(NAME ${ARG_NAME}
            COMMAND ${Python3_EXECUTABLE} ${BAGI_ENGINE_DIR}/tools/tables/tables.py check
                --manifest ${TABLES_MANIFEST} --out-dir ${TABLES_OUT_DIR} ${TABLES_STALE_ARGS})
        set_tests_properties(${ARG_NAME} PROPERTIES TIMEOUT 60)
    endfunction()

    # be_add_app_scenario_tests(<ExeTarget> DIR <folder> [INVARIANTS <module>])
    # One ctest entry <ExeTarget>Scenario.<file name without extension> per *.jsonl file of DIR (relative to the calling
    # CMakeLists): a scenario file (a recorded control session, tools/control/CLAUDE.md, "Scenario files") that
    # tools/control/bagi_play.py plays against the game executable. A new file shows up at the next build (the glob is
    # CONFIGURE_DEPENDS), with no CMake edit. Same rules as be_add_app_control_tests: call it from the game's CMakeLists,
    # a missing executable is a skip (77), a folder without files registers nothing. The scenarios share the lock of the
    # smoke test: each starts a game with the control API, and one lock keeps the games of one ctest run apart while the
    # unit tests run beside them (a port is chosen free per run; the player retries once when it was taken in between).
    # INVARIANTS (a Python module of the game, relative to the calling CMakeLists) adds a second entry per file,
    # <ExeTarget>QaReplay.<file name>: tools/qa/bagi_qa.py replay plays the same scenario with the generic checks and the
    # module's invariants after every call. A defect whose scenario has no `expect` that fails (a version that goes back,
    # a game's invariant) stays fixed too, which bagi_play alone does not see. The replay starts a fresh game from the
    # scenario header, so the header's flags must hold --headless and --manual-clock. Without INVARIANTS nothing changes.
    function(be_add_app_scenario_tests EXE_TARGET)
        cmake_parse_arguments(ARG "" "DIR;INVARIANTS" "" ${ARGN})
        if(NOT ARG_DIR)
            message(FATAL_ERROR "be_add_app_scenario_tests(${EXE_TARGET}): DIR is required")
        endif()
        if(NOT Python3_FOUND)
            message(WARNING "be_add_app_scenario_tests(${EXE_TARGET}): Python3 not found, the scenario tests are not registered")
            return()
        endif()
        be_target_serves_control(${EXE_TARGET} _SERVES_CONTROL)
        if(NOT _SERVES_CONTROL)
            message(STATUS "be_add_app_scenario_tests(${EXE_TARGET}): this build refuses the control API, no scenario tests")
            return()
        endif()

        cmake_path(ABSOLUTE_PATH ARG_DIR BASE_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} NORMALIZE OUTPUT_VARIABLE SCENARIO_DIR)
        if(ARG_INVARIANTS)
            cmake_path(ABSOLUTE_PATH ARG_INVARIANTS BASE_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} NORMALIZE OUTPUT_VARIABLE INVARIANTS_MODULE)
            if(NOT EXISTS ${INVARIANTS_MODULE})
                message(FATAL_ERROR "be_add_app_scenario_tests(${EXE_TARGET}): INVARIANTS file ${INVARIANTS_MODULE} does not exist")
            endif()
        endif()
        file(GLOB SCENARIO_FILES CONFIGURE_DEPENDS "${SCENARIO_DIR}/*.jsonl")
        foreach(SCENARIO_FILE IN LISTS SCENARIO_FILES)
            get_filename_component(SCENARIO_NAME ${SCENARIO_FILE} NAME_WE)
            set(TEST_NAME ${EXE_TARGET}Scenario.${SCENARIO_NAME})
            add_test(NAME ${TEST_NAME} COMMAND ${Python3_EXECUTABLE} ${BAGI_ENGINE_DIR}/tools/control/bagi_play.py $<TARGET_FILE:${EXE_TARGET}> ${SCENARIO_FILE})
            set_tests_properties(${TEST_NAME} PROPERTIES
                SKIP_RETURN_CODE 77
                TIMEOUT ${BE_APP_TEST_TIMEOUT}
                RESOURCE_LOCK bagi_control_smoke
                ENVIRONMENT "BAGI_ENGINE_DIR=${BAGI_ENGINE_DIR}"
                LABELS scenario
            )
            if(ARG_INVARIANTS)
                set(REPLAY_NAME ${EXE_TARGET}QaReplay.${SCENARIO_NAME})
                add_test(NAME ${REPLAY_NAME} COMMAND ${Python3_EXECUTABLE} ${BAGI_ENGINE_DIR}/tools/qa/bagi_qa.py replay --exe $<TARGET_FILE:${EXE_TARGET}> --invariants ${INVARIANTS_MODULE} ${SCENARIO_FILE})
                set_tests_properties(${REPLAY_NAME} PROPERTIES
                    SKIP_RETURN_CODE 77
                    TIMEOUT ${BE_APP_TEST_TIMEOUT}
                    RESOURCE_LOCK bagi_control_smoke
                    ENVIRONMENT "BAGI_ENGINE_DIR=${BAGI_ENGINE_DIR}"
                    LABELS scenario
                )
            endif()
        endforeach()
    endfunction()
endif()
