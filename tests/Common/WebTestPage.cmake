# be_add_web_test_page(<target> <module>): the gtest cases of the caller's folder, over <module>, compiled by Emscripten into a page that
# tools/web/tests/web_gl_tests.py runs in a headless browser (.claude/rules/tests-module.md, "GPU tests"). What the page of one renderer
# needs besides is the caller's.
function(be_add_web_test_page TARGET_NAME MODULE)
    file(GLOB _SOURCES
        "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/*.h"
    )

    add_executable(${TARGET_NAME} ${_SOURCES})
    source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}" PREFIX "Tests" FILES ${_SOURCES})
    set_target_properties(${TARGET_NAME} PROPERTIES FOLDER "Tests" SUFFIX "${BE_WEB_OUTPUT_SUFFIX}")

    # As be_add_app_tests, whose ctest entries a page cannot have
    target_precompile_headers(${TARGET_NAME} REUSE_FROM BagiTestPch)
    be_force_include_pch(${TARGET_NAME})
    target_compile_definitions(${TARGET_NAME} PRIVATE IMGUI_VULKAN_AVAILABLE=1 REFLECTION_GENERATED=1)
    target_include_directories(${TARGET_NAME} PRIVATE ${CMAKE_BINARY_DIR} ${BAGI_ENGINE_DIR}/tests)

    be_link_engine(${TARGET_NAME})
    # The module whole: what registers itself in it is named by no case
    target_link_libraries(${TARGET_NAME} PRIVATE BagiEngineTestSupport SDLModule AppsModule $<LINK_LIBRARY:WHOLE_ARCHIVE,${MODULE}>)

    set(_SHELL_FILE "${BAGI_ENGINE_DIR}/tests/Common/web_test_shell.html")
    target_link_options(${TARGET_NAME} PRIVATE
        -sALLOW_MEMORY_GROWTH=1
        -sSTACK_SIZE=5242880
        # The page tells the runner the exit code of the program
        -sEXIT_RUNTIME=1
        -sASSERTIONS=1
        "SHELL:--shell-file \"${_SHELL_FILE}\""
    )
    set_property(TARGET ${TARGET_NAME} APPEND PROPERTY LINK_DEPENDS "${_SHELL_FILE}")

    # The engine's content, which the cases read from the page's file system. The page has no shader tool, so the .shaderbin files of
    # the engine's shaders come from a desktop cook of any game (layer0 is the engine's)
    if(NOT ENGINE_WEB_SHADER_DIR)
        message(FATAL_ERROR "${TARGET_NAME} needs the shaders a desktop build cooked: cmake --build <desktop preset> --target BagiDemoCook, "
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
        target_link_options(${TARGET_NAME} PRIVATE "SHELL:--exclude-file \"${_PATTERN}\"")
    endforeach()
    foreach(_ENTRY IN LISTS _PRELOAD)
        string(REPLACE "--preload-file " "" _SPEC "${_ENTRY}")
        target_link_options(${TARGET_NAME} PRIVATE "SHELL:--preload-file \"${_SPEC}\"")
        be_web_parse_preload_spec(SPEC "${_SPEC}" FOLDER _FOLDER VIRTUAL _VIRTUAL)
        string(MAKE_C_IDENTIFIER "${_VIRTUAL}" _ID)
        be_web_content_inputs(OUT _CONTENT FOLDER "${_FOLDER}" STAMP "${CMAKE_CURRENT_BINARY_DIR}/web-content/${TARGET_NAME}${_ID}.txt")
        set_property(TARGET ${TARGET_NAME} APPEND PROPERTY LINK_DEPENDS ${_CONTENT})
    endforeach()
endfunction()
