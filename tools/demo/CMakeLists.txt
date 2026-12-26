# BagiDemo
# The engine's demo: an IApp with no rules and scenes of the engine's components, made to be looked at and edited (CLAUDE.md).
# A program of the engine repository, in tools/. Not a game of its own repository, so there is no standalone block.

be_add_module(Demo LINK
    BECoreModule
    EventsModule
    AppsModule
    PhysicsModule
    RuntimeModule  # the map document (src/Demo/Documents/) stands on the editor's document interface
    StressModule
)
be_add_app_reflection(DemoModule)

be_add_app_executable(BagiDemo
    APP_ROOT ${CMAKE_CURRENT_SOURCE_DIR}
    MODULES DemoModule StressModule
)

if(ENGINE_BUILD_TESTS)
    file(GLOB DEMO_TEST_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp")
    # WHOLE_ARCHIVE: the tests that load the shipped SceneConfig.xml name components no test references
    be_add_app_tests(DemoTests
        SOURCES ${DEMO_TEST_SOURCES}
        WHOLE_ARCHIVE DemoModule StressModule
    )
    be_add_app_control_tests(BagiDemo SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/tests/demo_smoke.py)
    # A game does not declare CONTROL_SERVER: its release build refuses --control, so everything that starts it with the control API is registered
    # only where the build serves it (cmake/CLAUDE.md, "The control server"), and BagiDemoControlRefused checks the refusal there
    be_target_serves_control(BagiDemo DEMO_SERVES_CONTROL)
    be_add_app_cook_test(BagiDemo)
    # BagiDemoAppSmoke: the macOS app of the demo, made from this build and run as on another person's Mac (tools/export/CLAUDE.md,
    # "An app's macOS app"). Not for a sanitizer build, whose runtime library no package carries
    if(CMAKE_SYSTEM_NAME STREQUAL "Darwin" AND Python3_FOUND AND ENGINE_WITH_REMOTE_CONTROL AND DEMO_SERVES_CONTROL AND NOT ENGINE_SANITIZE AND NOT ENGINE_FUZZ
       AND NOT CMAKE_CONFIGURATION_TYPES)
        add_test(NAME BagiDemoAppSmoke COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/demo_app_smoke.py
                 --exe $<TARGET_FILE:BagiDemo>)
        # TIMEOUT: the shaders of a package are cooked anew on a machine whose shader cache is empty
        set_tests_properties(BagiDemoAppSmoke PROPERTIES
            SKIP_RETURN_CODE 77
            TIMEOUT 300
            RESOURCE_LOCK bagi_control_smoke
            LABELS "smoke;extended"
            ENVIRONMENT "BAGI_ENGINE_DIR=${BAGI_ENGINE_DIR}"
        )
    endif()
    # BagiDemoWindowsPlaySmoke: the game's Windows zip from the real release export (`export.py --config release --app --play`, a build of its own
    # in build/export/), run in a window as on a friend's PC (tools/export/CLAUDE.md, "An app's Windows package"). The first run is a full
    # release build, hence the TIMEOUT. It starts the game with no control API and listens on nothing; the lock is the build folder it
    # shares with BagiPlayerWindowsProjectSmoke
    if(WIN32 AND Python3_FOUND AND NOT ENGINE_SANITIZE AND NOT ENGINE_FUZZ AND NOT CMAKE_CONFIGURATION_TYPES)
        add_test(NAME BagiDemoWindowsPlaySmoke COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/demo_windows_play_smoke.py)
        set_tests_properties(BagiDemoWindowsPlaySmoke PROPERTIES
            SKIP_RETURN_CODE 77
            TIMEOUT 3000
            RESOURCE_LOCK bagi_windows_export_build
            LABELS "smoke;extended"
            ENVIRONMENT "BAGI_ENGINE_DIR=${BAGI_ENGINE_DIR}"
        )
    endif()
    # BagiDemoScenario.title: sets the title text over the control API and compares the picture with references/title.png
    # (tolerance in the scenario file), the model of a scenario with a reference picture that guide/test-an-app.md excerpts.
    be_add_app_scenario_tests(BagiDemo DIR tests/scenarios)

    # BagiDemoEquivalence.gem: DemoGemHopComponent, the C++ twin of demo_gem.luau, answers as the script does (.claude/skills/script-port/SKILL.md).
    # gem_script plays the same file's expectations on the script, so that a scenario that stopped moving the gem cannot pass by comparing two gems at rest.
    if(Python3_FOUND AND DEMO_SERVES_CONTROL)
        set(GEM_SCENARIO ${CMAKE_CURRENT_SOURCE_DIR}/tests/equivalence/gem.jsonl)
        add_test(NAME BagiDemoEquivalence.gem COMMAND ${Python3_EXECUTABLE} ${BAGI_ENGINE_DIR}/tools/control/bagi_equivalence.py
            $<TARGET_FILE:BagiDemo> ${GEM_SCENARIO} --b-setup ${CMAKE_CURRENT_SOURCE_DIR}/tests/equivalence/gem_cpp_setup.jsonl)
        add_test(NAME BagiDemoEquivalence.gem_script COMMAND ${Python3_EXECUTABLE} ${BAGI_ENGINE_DIR}/tools/control/bagi_play.py $<TARGET_FILE:BagiDemo> ${GEM_SCENARIO})
        set_tests_properties(BagiDemoEquivalence.gem BagiDemoEquivalence.gem_script PROPERTIES
            SKIP_RETURN_CODE 77
            TIMEOUT 120
            RESOURCE_LOCK bagi_control_smoke
            LABELS scenario
        )
    endif()

    # The Python of the guide for people (docs/guide/scripts/, excerpted by the pages) must keep running: one entry per script,
    # BagiDemoGuideScript.<name>, with the lock of every test that starts a game. The path is the engine checkout, which holds the guide.
    # A new script needs no CMake edit. A script takes the game's path first and accepts --cleanup (every globbed script is called so); the record script removes its scenario folder with it.
    file(GLOB GUIDE_SCRIPTS CONFIGURE_DEPENDS "${BAGI_ENGINE_DIR}/docs/guide/scripts/*.py")
    if(NOT Python3_FOUND OR NOT DEMO_SERVES_CONTROL)
        set(GUIDE_SCRIPTS "")
    endif()
    foreach(GUIDE_SCRIPT IN LISTS GUIDE_SCRIPTS)
        get_filename_component(GUIDE_SCRIPT_NAME ${GUIDE_SCRIPT} NAME_WE)
        set(GUIDE_TEST_NAME BagiDemoGuideScript.${GUIDE_SCRIPT_NAME})
        add_test(NAME ${GUIDE_TEST_NAME} COMMAND ${Python3_EXECUTABLE} ${GUIDE_SCRIPT} $<TARGET_FILE:BagiDemo> --cleanup)
        set_tests_properties(${GUIDE_TEST_NAME} PROPERTIES
            SKIP_RETURN_CODE 77
            TIMEOUT 120
            RESOURCE_LOCK bagi_control_smoke
            LABELS smoke
        )
    endforeach()
endif()
