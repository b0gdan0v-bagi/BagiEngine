# BagiPlayer
# The generic game: it runs a project folder of data and scripts (CLAUDE.md), so making a game needs no C++.
# A program of the engine repository, in tools/. Not a game of its own repository, so there is no standalone block.

be_add_module(Player LINK
    BECoreModule
    EventsModule
    AppsModule
)
be_add_app_reflection(PlayerModule)

be_add_app_executable(BagiPlayer
    CONTROL_SERVER
    APP_ROOT ${CMAKE_CURRENT_SOURCE_DIR}
    MODULES PlayerModule
)

if(ENGINE_TARGET_WEB)
    # A bare page is the ready player of tools/export, which puts a project's pack beside it
    option(BAGI_PLAYER_WEB_BARE "The web page of BagiPlayer packs no project and loads project.json and project.data from beside it" OFF)
    if(BAGI_PLAYER_WEB_BARE)
        be_web_load_project_pack(BagiPlayer)
    else()
        be_web_preload_project(BagiPlayer ${CMAKE_CURRENT_SOURCE_DIR}/projects/sample)
    endif()
endif()

if(ENGINE_BUILD_TESTS)
    file(GLOB PLAYER_TEST_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp")
    # WHOLE_ARCHIVE: the game registers itself in a static initializer
    be_add_app_tests(PlayerTests
        SOURCES ${PLAYER_TEST_SOURCES}
        WHOLE_ARCHIVE PlayerModule
        SHARDS 2
    )
    be_add_app_control_tests(BagiPlayer SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/tests/player_smoke.py)
    be_add_app_cook_test(BagiPlayer)
    # The packages made from this build and run as on a friend's machine (tools/export/CLAUDE.md): the editor's macOS app, the flat
    # folder of its Windows package, which a Mac can make too, and the macOS app of a project folder. Not for a sanitizer build, whose
    # runtime library no package carries
    if((CMAKE_SYSTEM_NAME STREQUAL "Darwin" OR WIN32) AND Python3_FOUND AND ENGINE_WITH_REMOTE_CONTROL AND NOT ENGINE_SANITIZE
       AND NOT ENGINE_FUZZ AND NOT CMAKE_CONFIGURATION_TYPES AND BE_EDITOR_ENABLED)
        set(APP_SMOKE ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/app_smoke.py --exe $<TARGET_FILE:BagiPlayer>)
        add_test(NAME BagiEditorFlatAppSmoke COMMAND ${APP_SMOKE} --flat)
        set(APP_SMOKES BagiEditorFlatAppSmoke)
        if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
            add_test(NAME BagiEditorAppSmoke COMMAND ${APP_SMOKE})
            # The app the pipeline `macos` makes: the Chat workspace, nothing connected (tools/export/CLAUDE.md, "The macOS app")
            add_test(NAME BagiEditorChatAppSmoke COMMAND ${APP_SMOKE} --chat)
            # The app of a project folder of data, made from a copy of the sample (tools/export/CLAUDE.md, "A project's app")
            add_test(NAME BagiPlayerProjectAppSmoke COMMAND ${APP_SMOKE} --project-app)
            # The same app, made with no compiler and no Python by the Export button of the editor's app
            add_test(NAME BagiEditorExportSmoke COMMAND ${APP_SMOKE} --editor-export)
            list(APPEND APP_SMOKES BagiEditorAppSmoke BagiEditorChatAppSmoke BagiPlayerProjectAppSmoke BagiEditorExportSmoke)
        endif()
        # TIMEOUT: the shaders of a package are cooked anew on a machine whose shader cache is empty
        set_tests_properties(${APP_SMOKES} PROPERTIES
            SKIP_RETURN_CODE 77
            TIMEOUT 300
            RESOURCE_LOCK bagi_control_smoke
            LABELS "smoke;extended"
            ENVIRONMENT "BAGI_ENGINE_DIR=${BAGI_ENGINE_DIR}"
        )
        # A project made and played through the editor's MCP tools alone, by the recipes of its guide (tools/control/CLAUDE.md,
        # "The guide"): the built program in every run, the flat package of the editor in the full one
        set(DATA_ONLY ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/data_only_smoke.py --exe $<TARGET_FILE:BagiPlayer>)
        add_test(NAME BagiPlayerDataOnly COMMAND ${DATA_ONLY})
        add_test(NAME BagiPlayerDataOnlySealed COMMAND ${DATA_ONLY} --sealed)
        set_tests_properties(BagiPlayerDataOnly BagiPlayerDataOnlySealed PROPERTIES
            SKIP_RETURN_CODE 77
            RESOURCE_LOCK bagi_control_smoke
            ENVIRONMENT "BAGI_ENGINE_DIR=${BAGI_ENGINE_DIR}"
        )
        # It plays and walks in the time of a debug build, beside every other test of the run
        set_tests_properties(BagiPlayerDataOnly PROPERTIES TIMEOUT 240 LABELS "smoke")
        set_tests_properties(BagiPlayerDataOnlySealed PROPERTIES TIMEOUT 300 LABELS "smoke;extended")
    elseif(NOT BE_EDITOR_ENABLED)
        # A skip of a smoke test would redden a full run (tools/alltests), so they are left out instead
        message(STATUS "BagiPlayer: the smoke tests of the editor's packages need the editor, none is registered in this build")
    endif()
    # BagiPlayerWindowsProjectSmoke: the Windows zip of a project folder from the real release export (a build of its own in
    # build/export/), run as on a friend's PC (tools/export/windows/CLAUDE.md, "A project's app"). The export needs no editor. The first
    # run is a full release build, hence the TIMEOUT; the lock is the build folder it shares with BagiDemoWindowsPlaySmoke
    if(WIN32 AND Python3_FOUND AND NOT ENGINE_SANITIZE AND NOT ENGINE_FUZZ AND NOT CMAKE_CONFIGURATION_TYPES)
        add_test(NAME BagiPlayerWindowsProjectSmoke COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/windows_project_smoke.py)
        set_tests_properties(BagiPlayerWindowsProjectSmoke PROPERTIES
            SKIP_RETURN_CODE 77
            TIMEOUT 3000
            RESOURCE_LOCK bagi_windows_export_build
            LABELS "smoke;extended"
            ENVIRONMENT "BAGI_ENGINE_DIR=${BAGI_ENGINE_DIR}"
        )
    endif()
endif()
