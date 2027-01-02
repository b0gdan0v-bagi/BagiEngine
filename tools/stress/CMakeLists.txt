# BagiStress
# The engine's own stress app: an IApp with no rules and the scenes sprites, entities, ui, cube, physics, cubes, crowd, physics3d, vegetation, terrain, ride (with ENGINE_UI_RMLUI also rmlui) chosen by argument (CLAUDE.md).
# The engine's own runnable program, in tools/. Not a game of its own repository, so there is no standalone block.

be_add_module(Stress LINK
    BECoreModule
    EventsModule
    AppsModule
    PhysicsModule
    SDLModule
)
be_add_app_reflection(StressModule)

# The scene `rmlui` (many RmlUi contexts) exists only in a build with the RmlUi host; PUBLIC so StressTests and BagiStress see both
if(TARGET RmlUiHostModule)
    target_compile_definitions(StressModule PUBLIC STRESS_WITH_RMLUI=1)
    target_link_libraries(StressModule PUBLIC RmlUiHostModule)
endif()

be_add_app_executable(BagiStress
    CONTROL_SERVER
    APP_ROOT ${CMAKE_CURRENT_SOURCE_DIR}
    MODULES StressModule
)

if(ENGINE_BUILD_TESTS)
    file(GLOB STRESS_TEST_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp")
    # WHOLE_ARCHIVE: the tests that load the shipped SceneConfig.xml name components no test references
    be_add_app_tests(StressTests
        SOURCES ${STRESS_TEST_SOURCES}
        WHOLE_ARCHIVE StressModule
    )
    # the control smoke of the app: its own script (a fresh game per scene, the check of the app's log), one entry per
    # part so that no entry runs close to its limit on a loaded machine. A backend added to GPU_SCENARIOS of the script
    # needs its entry here, or nothing runs it
    be_add_app_control_tests(BagiStress SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/tests/stress_smoke.py ARGS --part headless)
    foreach(backend sdl-gpu vulkan sdl-gpu-api)
        be_add_app_control_tests(BagiStress SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/tests/stress_smoke.py NAME_SUFFIX ${backend} ARGS --part ${backend})
    endforeach()
    # the editor attached to the app over two processes (src/Widgets/RemoteEditor); it takes the smoke lock for the control port
    if(Python3_FOUND)
        if(BE_EDITOR_ENABLED)
            add_test(NAME BagiStressAttachSmoke
                COMMAND ${Python3_EXECUTABLE} ${BAGI_ENGINE_DIR}/tools/control/tests/attach_smoke.py --exe $<TARGET_FILE:BagiStress>)
            set_tests_properties(BagiStressAttachSmoke PROPERTIES
                SKIP_RETURN_CODE 77
                TIMEOUT ${BE_APP_TEST_TIMEOUT}
                RESOURCE_LOCK bagi_control_smoke
                ENVIRONMENT "BAGI_ENGINE_DIR=${BAGI_ENGINE_DIR}"
                LABELS smoke
            )
        else()
            # A skip of a smoke test would redden a full run (tools/alltests), so it is left out instead
            message(STATUS "BagiStress: the attach smoke needs the editor, it is not registered in this build")
        endif()
        # frames on demand over a real program (BECore/Time/CLAUDE.md, "The loop"); it takes the smoke lock for the control port
        add_test(NAME BagiStressFramesSmoke
            COMMAND ${Python3_EXECUTABLE} ${BAGI_ENGINE_DIR}/tools/control/tests/frames_smoke.py --exe $<TARGET_FILE:BagiStress>)
        set_tests_properties(BagiStressFramesSmoke PROPERTIES
            SKIP_RETURN_CODE 77
            TIMEOUT ${BE_APP_TEST_TIMEOUT}
            RESOURCE_LOCK bagi_control_smoke
            LABELS smoke
        )
        # an unused headless program quits by itself (--idle-exit, .claude/rules/control-startup.md); the same lock for the port
        add_test(NAME BagiStressIdleExitSmoke
            COMMAND ${Python3_EXECUTABLE} ${BAGI_ENGINE_DIR}/tools/control/tests/idle_exit_smoke.py --exe $<TARGET_FILE:BagiStress>)
        set_tests_properties(BagiStressIdleExitSmoke PROPERTIES
            SKIP_RETURN_CODE 77
            TIMEOUT ${BE_APP_TEST_TIMEOUT}
            RESOURCE_LOCK bagi_control_smoke
            LABELS smoke
        )
        # a start that fails shuts down what it started (Application::Initialize); the same lock for the port
        add_test(NAME BagiStressStartFailureSmoke
            COMMAND ${Python3_EXECUTABLE} ${BAGI_ENGINE_DIR}/tools/control/tests/start_failure_smoke.py --exe $<TARGET_FILE:BagiStress>)
        set_tests_properties(BagiStressStartFailureSmoke PROPERTIES
            SKIP_RETURN_CODE 77
            TIMEOUT ${BE_APP_TEST_TIMEOUT}
            RESOURCE_LOCK bagi_control_smoke
            LABELS smoke
        )
        # the editor's own MCP server over a real program and the HTTP client of the `mcp` package; the smoke lock for the control port
        if(BE_EDITOR_ENABLED AND ENGINE_WITH_REMOTE_CONTROL)
            add_test(NAME BagiEditorMcpSmoke
                COMMAND ${Python3_EXECUTABLE} ${BAGI_ENGINE_DIR}/tools/control/tests/mcp_smoke.py --exe $<TARGET_FILE:BagiStress>)
            set_tests_properties(BagiEditorMcpSmoke PROPERTIES
                SKIP_RETURN_CODE 77
                TIMEOUT ${BE_APP_TEST_TIMEOUT}
                RESOURCE_LOCK bagi_control_smoke
                LABELS smoke
            )
            # an agent restarts and quits the editor: two starts, and the second program is not ctest's child (it has an idle limit)
            add_test(NAME BagiEditorMcpRelaunchSmoke
                COMMAND ${Python3_EXECUTABLE} ${BAGI_ENGINE_DIR}/tools/control/tests/mcp_relaunch_smoke.py --exe $<TARGET_FILE:BagiStress>)
            set_tests_properties(BagiEditorMcpRelaunchSmoke PROPERTIES
                SKIP_RETURN_CODE 77
                TIMEOUT ${BE_APP_TEST_TIMEOUT}
                RESOURCE_LOCK bagi_control_smoke
                LABELS smoke
            )
        endif()
    endif()
    # the cook of the app's content, read back against the XML: every config of the engine, including the widgets
    # that only this executable can make
    be_add_app_cook_test(BagiStress)
    # the recorded control sessions of the app (tests/scenarios/*.jsonl), played by tools/control/bagi_play.py and replayed
    # with the generic checks and qa/invariants.py by tools/qa/bagi_qa.py
    be_add_app_scenario_tests(BagiStress DIR tests/scenarios INVARIANTS qa/invariants.py)
endif()
