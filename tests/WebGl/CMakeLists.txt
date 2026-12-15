# BagiWebGlTests: the tests of WebGlModule, compiled by Emscripten into a page that tools/web/tests/web_gl_tests.py runs in a headless browser
# (.claude/rules/tests-module.md, "GPU tests"). Added by the root CMakeLists.txt with ENGINE_WEB_GL_TESTS.

file(GLOB WEB_GL_TESTS_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/*.h"
)

add_executable(BagiWebGlTests ${WEB_GL_TESTS_SOURCES})
source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}" PREFIX "Tests" FILES ${WEB_GL_TESTS_SOURCES})
set_target_properties(BagiWebGlTests PROPERTIES FOLDER "Tests" SUFFIX "${BE_WEB_OUTPUT_SUFFIX}")

# As be_add_game_tests, whose ctest entries a page cannot have
target_precompile_headers(BagiWebGlTests REUSE_FROM BagiTestPch)
be_force_include_pch(BagiWebGlTests)
target_compile_definitions(BagiWebGlTests PRIVATE IMGUI_VULKAN_AVAILABLE=1 REFLECTION_GENERATED=1)
target_include_directories(BagiWebGlTests PRIVATE ${CMAKE_BINARY_DIR} ${BAGI_ENGINE_DIR}/tests)

be_link_engine(BagiWebGlTests)
# The module whole: what registers itself in it is named by no case
target_link_libraries(BagiWebGlTests PRIVATE BagiEngineTestSupport SDLModule GamesModule $<LINK_LIBRARY:WHOLE_ARCHIVE,WebGlModule>)

set(_SHELL_FILE "${CMAKE_CURRENT_SOURCE_DIR}/shell.html")
target_link_options(BagiWebGlTests PRIVATE
    -sALLOW_MEMORY_GROWTH=1
    -sSTACK_SIZE=5242880
    -sMIN_WEBGL_VERSION=2
    -sMAX_WEBGL_VERSION=2
    # The page tells the runner the exit code of the program
    -sEXIT_RUNTIME=1
    -sASSERTIONS=1
    "SHELL:--shell-file \"${_SHELL_FILE}\""
)
set_property(TARGET BagiWebGlTests APPEND PROPERTY LINK_DEPENDS "${_SHELL_FILE}")

# The engine's content, which the cases read from the page's file system. The page has no shader tool, so the .shaderbin files of
# the engine's shaders come from a desktop cook of any game (layer0 is the engine's)
if(NOT ENGINE_WEB_SHADER_DIR)
    message(FATAL_ERROR "BagiWebGlTests needs the shaders a desktop build cooked: cmake --build <desktop preset> --target BagiDemoCook, "
        "then pass -DENGINE_WEB_SHADER_DIR=<desktop build>/cooked/BagiDemo")
endif()
be_web_preload_args(OUT _PRELOAD ENGINE_ROOT "${BAGI_ENGINE_DIR}" SHADER_DIR "${ENGINE_WEB_SHADER_DIR}" MISSING _MISSING)
if(_MISSING)
    string(REPLACE ";" "\n  " _MISSING_TEXT "${_MISSING}")
    message(FATAL_ERROR "ENGINE_WEB_SHADER_DIR=${ENGINE_WEB_SHADER_DIR} lacks:\n  ${_MISSING_TEXT}\n"
        "Cook the shaders with a desktop build: cmake --build <desktop preset> --target BagiDemoCook, then pass <desktop build>/cooked/BagiDemo")
endif()
be_web_exclude_args(OUT _EXCLUDES)
foreach(_ENTRY IN LISTS _EXCLUDES)
    string(REPLACE "--exclude-file " "" _PATTERN "${_ENTRY}")
    target_link_options(BagiWebGlTests PRIVATE "SHELL:--exclude-file \"${_PATTERN}\"")
endforeach()
foreach(_ENTRY IN LISTS _PRELOAD)
    string(REPLACE "--preload-file " "" _SPEC "${_ENTRY}")
    target_link_options(BagiWebGlTests PRIVATE "SHELL:--preload-file \"${_SPEC}\"")
    be_web_parse_preload_spec(SPEC "${_SPEC}" FOLDER _FOLDER VIRTUAL _VIRTUAL)
    string(MAKE_C_IDENTIFIER "${_VIRTUAL}" _ID)
    be_web_content_inputs(OUT _CONTENT FOLDER "${_FOLDER}" STAMP "${CMAKE_CURRENT_BINARY_DIR}/web-content/BagiWebGlTests${_ID}.txt")
    set_property(TARGET BagiWebGlTests APPEND PROPERTY LINK_DEPENDS ${_CONTENT})
endforeach()

# The sample model of a skinning case, which names it beside the case's own source: preloaded at the path it has on this machine
set(_SAMPLE_MODEL "${BAGI_ENGINE_DIR}/tests/BECore/ModelData/sample_rig.glb")
string(REPLACE "@" "@@" _SAMPLE_SOURCE "${_SAMPLE_MODEL}")
target_link_options(BagiWebGlTests PRIVATE "SHELL:--preload-file \"${_SAMPLE_SOURCE}@${_SAMPLE_MODEL}\"")
set_property(TARGET BagiWebGlTests APPEND PROPERTY LINK_DEPENDS "${_SAMPLE_MODEL}")

# Pictures with their cooked files beside them, since a page has no encoder. After a change of the cooked format (kTextureCookVersion):
# BagiTextureCook tests/WebGl/CookedSample
target_link_options(BagiWebGlTests PRIVATE "SHELL:--preload-file \"${CMAKE_CURRENT_SOURCE_DIR}/CookedSample/assets@/cooked_sample\"")
file(GLOB _COOKED_SAMPLE CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/CookedSample/assets/*")
set_property(TARGET BagiWebGlTests APPEND PROPERTY LINK_DEPENDS ${_COOKED_SAMPLE})
