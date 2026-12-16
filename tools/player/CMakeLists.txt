# BagiPlayer
# The generic game: it runs a project folder of data and scripts (CLAUDE.md), so making a game needs no C++.
# A program of the engine repository, in tools/. Not a game of its own repository, so there is no standalone block.

be_add_module(Player LINK
    BECoreModule
    EventsModule
    GamesModule
)
be_add_game_reflection(PlayerModule)

be_add_game_executable(BagiPlayer
    GAME_ROOT ${CMAKE_CURRENT_SOURCE_DIR}
    MODULES PlayerModule
)

if(ENGINE_TARGET_WEB)
    be_web_preload_project(BagiPlayer ${CMAKE_CURRENT_SOURCE_DIR}/projects/sample)
endif()

if(ENGINE_BUILD_TESTS)
    file(GLOB PLAYER_TEST_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp")
    # WHOLE_ARCHIVE: the game registers itself in a static initializer
    be_add_game_tests(PlayerTests
        SOURCES ${PLAYER_TEST_SOURCES}
        WHOLE_ARCHIVE PlayerModule
        SHARDS 2
    )
    be_add_game_control_tests(BagiPlayer SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/tests/player_smoke.py)
    be_add_game_cook_test(BagiPlayer)
    # The packages of the editor, made from this build and run as on a friend's machine (tools/export/CLAUDE.md): the macOS app, and
    # the flat folder of the Windows package, which a Mac can make too. Not for a sanitizer build, whose runtime library no package carries
    if((CMAKE_SYSTEM_NAME STREQUAL "Darwin" OR WIN32) AND Python3_FOUND AND ENGINE_WITH_REMOTE_CONTROL AND NOT ENGINE_SANITIZE
       AND NOT ENGINE_FUZZ AND NOT CMAKE_CONFIGURATION_TYPES)
        set(APP_SMOKE ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/app_smoke.py --exe $<TARGET_FILE:BagiPlayer>)
        add_test(NAME BagiEditorFlatAppSmoke COMMAND ${APP_SMOKE} --flat)
        set(APP_SMOKES BagiEditorFlatAppSmoke)
        if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
            add_test(NAME BagiEditorAppSmoke COMMAND ${APP_SMOKE})
            # The app the pipeline `macos` makes: the Agents workspace, nothing connected (tools/export/CLAUDE.md, "--chat")
            add_test(NAME BagiEditorAgentsAppSmoke COMMAND ${APP_SMOKE} --chat)
            # A person without C++ makes a snake in the app, the maker a script in place of a model (e2e/CLAUDE.md)
            add_test(NAME BagiEditorNoCppSmoke COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/e2e/nocpp.py
                     run --maker reference --exe $<TARGET_FILE:BagiPlayer>)
            list(APPEND APP_SMOKES BagiEditorAppSmoke BagiEditorAgentsAppSmoke BagiEditorNoCppSmoke)
        endif()
        # TIMEOUT: the shaders of a package are cooked anew on a machine whose shader cache is empty
        set_tests_properties(${APP_SMOKES} PROPERTIES
            SKIP_RETURN_CODE 77
            TIMEOUT 300
            RESOURCE_LOCK bagi_control_smoke
            LABELS "smoke;extended"
            ENVIRONMENT "BAGI_ENGINE_DIR=${BAGI_ENGINE_DIR}"
        )
    endif()
endif()
