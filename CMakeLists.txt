cmake_minimum_required(VERSION 3.31)
project(BagiEngine)

# Engine setup (dependencies, options, modules) and the be_* functions that games build on
include(cmake/BagiEngine.cmake)

if(ENGINE_BUILD_TESTS)
    add_subdirectory(tests)
    # The GPU tests are an executable of their own, so that BagiEngineTests needs no Vulkan loader
    if(ENGINE_WITH_VULKAN)
        add_subdirectory(tests/Vulkan)
    endif()
    if(ENGINE_WITH_SDL_GPU)
        add_subdirectory(tests/SdlGpu)
    endif()
endif()

# The cases of the browser's renderers, pages of their own that a browser runs: no ctest entry (tools/web/tests/web_gl_tests.py)
if(ENGINE_WEB_GL_TESTS)
    add_subdirectory(tests/WebGl)
endif()
if(ENGINE_WEB_GPU_TESTS)
    add_subdirectory(tests/WebGpu)
endif()

# The engine's own 2D stress app (BagiStress): perf and control-smoke target
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/tools/stress/CMakeLists.txt)
    add_subdirectory(tools/stress)
endif()

# The engine's demo scene (BagiDemo): the game of the editor page
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/tools/demo/CMakeLists.txt)
    add_subdirectory(tools/demo)
endif()

# The generic game that runs a project folder of data (BagiPlayer)
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/tools/player/CMakeLists.txt)
    add_subdirectory(tools/player)
endif()

if(MSVC AND TARGET BagiStress)
    set_property(DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} PROPERTY VS_STARTUP_PROJECT BagiStress)
endif()
