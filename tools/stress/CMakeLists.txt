# BagiStress
# The engine's own stress app: an IGame with no rules and the scenes sprites, entities, ui, cube, physics, cubes, crowd (with ENGINE_UI_RMLUI also rmlui) chosen by argument (CLAUDE.md).
# The engine's own runnable program, in tools/. Not a game of its own repository, so there is no standalone block.

be_add_module(Stress LINK
    BECoreModule
    EventsModule
    GamesModule
    PhysicsModule
    SDLModule
)
be_add_game_reflection(StressModule)

# The scene `rmlui` (many RmlUi contexts) exists only in a build with the RmlUi host; PUBLIC so StressTests and BagiStress see both
if(TARGET RmlUiHostModule)
    target_compile_definitions(StressModule PUBLIC STRESS_WITH_RMLUI=1)
    target_link_libraries(StressModule PUBLIC RmlUiHostModule)
endif()

be_add_game_executable(BagiStress
    GAME_ROOT ${CMAKE_CURRENT_SOURCE_DIR}
    MODULES StressModule
)

if(ENGINE_BUILD_TESTS)
    file(GLOB STRESS_TEST_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp")
    # WHOLE_ARCHIVE: the tests that load the shipped SceneConfig.xml name components no test references
    be_add_game_tests(StressTests
        SOURCES ${STRESS_TEST_SOURCES}
        WHOLE_ARCHIVE StressModule
    )
    # the control smoke of the app: its own script (a fresh game per scene, the check of the game's log)
    be_add_game_control_tests(BagiStress SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/tests/stress_smoke.py)
    # the editor attached to the app over two processes (src/Widgets/RemoteEditor); it takes the smoke lock for the control port
    if(Python3_FOUND)
        add_test(NAME BagiStressAttachSmoke
            COMMAND ${Python3_EXECUTABLE} ${BAGI_ENGINE_DIR}/tools/control/tests/attach_smoke.py --exe $<TARGET_FILE:BagiStress>)
        set_tests_properties(BagiStressAttachSmoke PROPERTIES
            SKIP_RETURN_CODE 77
            TIMEOUT 120
            RESOURCE_LOCK bagi_control_smoke
            ENVIRONMENT "BAGI_ENGINE_DIR=${BAGI_ENGINE_DIR}"
            LABELS smoke
        )
        # frames on demand over a real program (BECore/Time/CLAUDE.md, "The loop"); it takes the smoke lock for the control port
        add_test(NAME BagiStressFramesSmoke
            COMMAND ${Python3_EXECUTABLE} ${BAGI_ENGINE_DIR}/tools/control/tests/frames_smoke.py --exe $<TARGET_FILE:BagiStress>)
        set_tests_properties(BagiStressFramesSmoke PROPERTIES
            SKIP_RETURN_CODE 77
            TIMEOUT 120
            RESOURCE_LOCK bagi_control_smoke
            LABELS smoke
        )
        # an unused headless program quits by itself (--idle-exit, .claude/rules/control-startup.md); the same lock for the port
        add_test(NAME BagiStressIdleExitSmoke
            COMMAND ${Python3_EXECUTABLE} ${BAGI_ENGINE_DIR}/tools/control/tests/idle_exit_smoke.py --exe $<TARGET_FILE:BagiStress>)
        set_tests_properties(BagiStressIdleExitSmoke PROPERTIES
            SKIP_RETURN_CODE 77
            TIMEOUT 120
            RESOURCE_LOCK bagi_control_smoke
            LABELS smoke
        )
        # a start that fails shuts down what it started (Application::Initialize); the same lock for the port
        add_test(NAME BagiStressStartFailureSmoke
            COMMAND ${Python3_EXECUTABLE} ${BAGI_ENGINE_DIR}/tools/control/tests/start_failure_smoke.py --exe $<TARGET_FILE:BagiStress>)
        set_tests_properties(BagiStressStartFailureSmoke PROPERTIES
            SKIP_RETURN_CODE 77
            TIMEOUT 120
            RESOURCE_LOCK bagi_control_smoke
            LABELS smoke
        )
        # the editor's own MCP server over a real program and the HTTP client of the `mcp` package; the smoke lock for the control port
        if(BE_EDITOR_ENABLED AND ENGINE_WITH_REMOTE_CONTROL)
            add_test(NAME BagiEditorMcpSmoke
                COMMAND ${Python3_EXECUTABLE} ${BAGI_ENGINE_DIR}/tools/control/tests/mcp_smoke.py --exe $<TARGET_FILE:BagiStress>)
            set_tests_properties(BagiEditorMcpSmoke PROPERTIES
                SKIP_RETURN_CODE 77
                TIMEOUT 120
                RESOURCE_LOCK bagi_control_smoke
                LABELS smoke
            )
            # the chat whose agent is inside the editor, over the fake `claude` of tools/agentchat: Start, a turn, Revert turn
            add_test(NAME BagiEditorAgentChatSmoke
                COMMAND ${Python3_EXECUTABLE} ${BAGI_ENGINE_DIR}/tools/agentchat/runner_check.py --exe $<TARGET_FILE:BagiStress>)
            set_tests_properties(BagiEditorAgentChatSmoke PROPERTIES
                SKIP_RETURN_CODE 77
                TIMEOUT 120
                RESOURCE_LOCK bagi_control_smoke
                LABELS smoke
            )
        endif()
    endif()
    # the cook of the app's content, read back against the XML: every config of the engine, including the widgets
    # that only this executable can make
    be_add_game_cook_test(BagiStress)
    # the recorded control sessions of the app (tests/scenarios/*.jsonl), played by tools/control/bagi_play.py and replayed
    # with the generic checks and qa/invariants.py by tools/qa/bagi_qa.py
    be_add_game_scenario_tests(BagiStress DIR tests/scenarios INVARIANTS qa/invariants.py)
endif()
