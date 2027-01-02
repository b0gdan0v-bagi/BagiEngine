# Tests CMake Configuration
# Standalone GoogleTest executable for the engine. Common/ is the shared test support library (BagiEngineTestSupport),
# built by cmake/BagiEngine.cmake. A game's tests live in the repository of the game.

file(GLOB_RECURSE TESTS_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/BECore/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/BECore/*.h"
)

# A build without the editor (BE_WITH_EDITOR, cmake/BagiEngine.cmake) has no code behind the editor's headers, so a test that includes one, directly or
# through a header of the tests, stays out. Read from the includes at configure time: a new editor test needs no line here.
set(EDITOR_ONLY_TEST_HEADERS)  # for BagiHeadersStandalone, below
if(NOT BE_EDITOR_ENABLED)
    file(GLOB_RECURSE SEARCHED_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/Common/*.h")
    list(APPEND SEARCHED_SOURCES ${TESTS_SOURCES})
    # Apps/AppEditorTools.h is empty without the editor
    set(EDITOR_INCLUDES "Widgets/(${BE_EDITOR_WIDGET_FOLDERS})/|Apps/AppEditorTools\\.h")
    while(EDITOR_INCLUDES)
        set(EDITOR_TEST_HEADERS)
        foreach(SOURCE IN LISTS SEARCHED_SOURCES)
            file(STRINGS "${SOURCE}" EDITOR_INCLUDE REGEX "^#include [<\"](${EDITOR_INCLUDES})" LIMIT_COUNT 1)
            if(EDITOR_INCLUDE)
                list(REMOVE_ITEM SEARCHED_SOURCES "${SOURCE}")
                list(REMOVE_ITEM TESTS_SOURCES "${SOURCE}")
                if(SOURCE MATCHES "\\.h$")
                    list(APPEND EDITOR_ONLY_TEST_HEADERS "${SOURCE}")
                    cmake_path(GET SOURCE FILENAME HEADER_NAME)
                    string(REPLACE "." "\\." HEADER_NAME "${HEADER_NAME}")
                    list(APPEND EDITOR_TEST_HEADERS "${HEADER_NAME}")
                endif()
            endif()
        endforeach()
        # The next round: who includes the headers this one found
        list(JOIN EDITOR_TEST_HEADERS "|" EDITOR_INCLUDES)
        if(EDITOR_INCLUDES)
            set(EDITOR_INCLUDES "([^>\"]*/)?(${EDITOR_INCLUDES})[>\"]")
        endif()
    endwhile()
endif()

# Tests of the RmlUi host exist only when the host is built
if(ENGINE_UI_RMLUI)
    file(GLOB_RECURSE RMLUI_TESTS_SOURCES
        "${CMAKE_CURRENT_SOURCE_DIR}/RmlUiHost/*.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/RmlUiHost/*.h"
    )
    list(APPEND TESTS_SOURCES ${RMLUI_TESTS_SOURCES})
endif()

# A wrong LOG_X format must not compile: each case of CompileFail/LogFormat.cpp is an object target outside "all", and the ctest builds them
# one after the other (CheckCompileFail.cmake; the control case must build, the others must fail). One test, because two concurrent
# `cmake --build` of one build folder race on the ninja log.
set(LOG_FORMAT_CASES ok error error error)
set(LOG_FORMAT_CASE_TARGETS)
foreach(CASE_INDEX RANGE 0 3)
    list(GET LOG_FORMAT_CASES ${CASE_INDEX} CASE_EXPECTED)
    set(CASE_TARGET BagiLogFormatCase${CASE_INDEX})
    add_library(${CASE_TARGET} OBJECT EXCLUDE_FROM_ALL CompileFail/LogFormat.cpp)
    target_compile_definitions(${CASE_TARGET} PRIVATE LOG_FORMAT_CASE=${CASE_INDEX})
    target_link_libraries(${CASE_TARGET} PRIVATE BECoreModule)
    list(APPEND LOG_FORMAT_CASE_TARGETS "${CASE_TARGET}:${CASE_EXPECTED}")
endforeach()
add_test(NAME BagiLogFormatCompileFail
    COMMAND ${CMAKE_COMMAND} -DBUILD_DIR=${CMAKE_BINARY_DIR} -DCONFIG=$<CONFIG> "-DCASE_TARGETS=${LOG_FORMAT_CASE_TARGETS}"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/CompileFail/CheckCompileFail.cmake)
# RUN_SERIAL: with a stale tree the build of a case rebuilds BECoreModule on every core and starves the timed shards, or Ninja re-runs
# configure in the folder the other tests are running from.
set_tests_properties(BagiLogFormatCompileFail PROPERTIES RUN_SERIAL TRUE TIMEOUT 300)

# The fuzz targets: a library of its own, because the libFuzzer executables (cmake/BagiFuzz.cmake) link the same functions
add_subdirectory(Fuzz)

# The set of native programs the engine's tests and benchmark run: the formulas, the tool that writes their C++ and the generated file the next line
# gives BagiEngineTests (tests/NativePrograms/CMakeLists.txt)
add_subdirectory(NativePrograms)

# Box2D's determinism scene, whose golden numbers (determinism.h) are upstream's own, so a new tag brings its own reference. C, without the PCH
set(BOX2D_SHARED_DIR ${BAGI_ENGINE_DIR}/src/Modules/box2d/box2d/shared)
add_library(BagiBox2dDeterminismScene STATIC ${BOX2D_SHARED_DIR}/determinism.c)
set_target_properties(BagiBox2dDeterminismScene PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED ON FOLDER "Tests")
target_include_directories(BagiBox2dDeterminismScene PUBLIC ${BOX2D_SHARED_DIR})
target_link_libraries(BagiBox2dDeterminismScene PUBLIC box2d)
target_compile_options(BagiBox2dDeterminismScene PRIVATE ${BE_DETERMINISTIC_FLOAT_OPTION})

# RuntimeModule whole: the panel models register in static initializers, and the shipped panels name models no test names (cl emits an
# inline vtable in every unit that uses it, so nothing else pulls such a model's object out of the archive)
be_add_app_tests(BagiEngineTests SOURCES ${TESTS_SOURCES} LINK RemoteControlModule RoomsModule RoomClientModule RoomStoreModule RoomServerModule BagiFuzzTargets BagiNativeProgramSet box2d Jolt BagiBox2dDeterminismScene
    WHOLE_ARCHIVE RuntimeModule)

# The program the tests of the Windows pseudo console start in it: plain Win32, so what it reports is what the system gave it
if(WIN32 AND BE_EDITOR_ENABLED)
    add_executable(BagiPtyProbe PtyProbe/PtyProbe.cpp)
    set_target_properties(BagiPtyProbe PROPERTIES FOLDER "Tests")
    add_dependencies(BagiEngineTests BagiPtyProbe)
    # On the sources that start it only: a path on the whole target would keep checkouts from sharing compiled objects
    set_source_files_properties("${CMAKE_CURRENT_SOURCE_DIR}/BECore/TerminalPtyWindowsTest.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/BECore/TerminalChatsEndingTest.cpp"
        PROPERTIES COMPILE_DEFINITIONS "BAGI_PTY_PROBE_PATH=\"$<TARGET_FILE:BagiPtyProbe>\"")
endif()

# The cook of the textures exists on a desktop only
if(TARGET TextureCookModule)
    target_link_libraries(BagiEngineTests PRIVATE TextureCookModule)
endif()

# The engine's own content is at the version its steps end at. The dependency builds the program the entry runs with the tests
if(TARGET BagiMigrate)
    add_dependencies(BagiEngineTests BagiMigrate)
    add_test(NAME BagiMigrateCheck COMMAND BagiMigrate ${BAGI_ENGINE_DIR} --check)
endif()

# The physics tests build Box2D's inputs with its inline math, so they follow its float rule
file(GLOB PHYSICS_TEST_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/BECore/Physics/*.cpp")
set_source_files_properties(${PHYSICS_TEST_SOURCES} PROPERTIES COMPILE_OPTIONS "${BE_DETERMINISTIC_FLOAT_OPTION}")

# The tests of the SQLite store look into a database file with SQLite itself
if(BE_ROOMSTORE_SQLITE_TARGET)
    target_link_libraries(BagiEngineTests PRIVATE ${BE_ROOMSTORE_SQLITE_TARGET})
endif()
be_add_native_programs(BagiEngineTests GENERATOR BagiNativeProgramsTool)

# The tests that compare the bits of a program with plain C++ compile without floating-point contraction, as the interpreter does
# (src/Modules/BECore/CMakeLists.txt): in Release the compiler fuses the reference's multiply and add, which rounds once, and the
# interpreter's two instructions do not (Lerp of a large float: -inf against -1.7e38)
set_source_files_properties(
    "${CMAKE_CURRENT_SOURCE_DIR}/BECore/ProgramInterpreterTest.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/BECore/BlockProgramTest.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/BECore/ValueProgramLoadTest.cpp"
    PROPERTIES COMPILE_OPTIONS "$<IF:$<CXX_COMPILER_ID:MSVC>,/fp:precise,-ffp-contract=off>"
)

# The FuzzCorpus cases of the shards only replay the corpus; this entry runs them again with the mutations (tests/Fuzz/CLAUDE.md). 50000 per target
# of cost weight 1 is about 2 s in Debug; the targets run one after the other in this one process.
# A filter that matches nothing (a renamed instantiation) exits 0, and the vendored gtest has no --gtest_fail_if_no_test_selected: the
# count line fails it instead. FAIL_, not PASS_REGULAR_EXPRESSION, which would stop ctest from reading the exit code.
add_test(NAME BagiFuzzMutations COMMAND BagiEngineTests --gtest_filter=FuzzCorpus/* --gtest_brief=1)
set_tests_properties(BagiFuzzMutations PROPERTIES
    WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
    FAIL_REGULAR_EXPRESSION "\\] 0 tests from 0 test suites ran"
    ENVIRONMENT "BAGI_FUZZ_ITERATIONS=50000"
    LABELS extended)

# SceneEditSequenceTest walks a few seeded sequences in the shards; this entry walks many more
add_test(NAME BagiEditSequences COMMAND BagiEngineTests --gtest_filter=SceneEditSequenceTest.* --gtest_brief=1)
set_tests_properties(BagiEditSequences PROPERTIES
    WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
    FAIL_REGULAR_EXPRESSION "\\] 0 tests from 0 test suites ran"
    ENVIRONMENT "BAGI_EDIT_SEQUENCES=300"
    TIMEOUT 1800
    LABELS extended)

# The cases over the real OS watch backend wait for the platform (fseventsd drops events on a busy machine and a case sits out its wait), so the
# shards and the perf run skip them (tests/Common/NativeFileWatch.h) and this entry runs them, with the polling and facade cases of the same files.
# No test preset runs the label: `ctest --test-dir build/<preset> -L native-watch` after a change of the backends (.claude/rules/todo-project.md)
add_test(NAME BagiNativeFileWatch COMMAND BagiEngineTests --gtest_filter=FileWatchBackend*:FileWatcherFSEventsRescanTest.* --gtest_brief=1)
set_tests_properties(BagiNativeFileWatch PROPERTIES
    WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
    FAIL_REGULAR_EXPRESSION "\\] 0 tests from 0 test suites ran"
    ENVIRONMENT "BAGI_NATIVE_FILEWATCH_TESTS=1"
    LABELS native-watch)

# VulkanSwapchainPolicy.h is header only (<vulkan/vulkan.h>, BECore's EnumUtils.h for SwapchainStatus and
# SwapchainRecreateResult, and the standard library), so the test needs the headers and the include path but not
# VulkanModule: its loader library is not deployed next to the test executable (BagiEngineTests links BECore).
target_link_libraries(BagiEngineTests PRIVATE Vulkan::Headers)
target_include_directories(BagiEngineTests PRIVATE ${BAGI_ENGINE_DIR}/src/Modules/Vulkan/src)

# THIRD_PARTY_NOTICES.md against the tree: a new vendored library, external folder, font or vendored file without its row fails
if(Python3_FOUND)
    add_test(NAME BagiThirdPartyNotices
        COMMAND ${Python3_EXECUTABLE} ${BAGI_ENGINE_DIR}/CI/scripts/check_third_party_notices.py --root ${BAGI_ENGINE_DIR})
    # the fragments of changelog/, CHANGELOG.md and the version header agree (tools/changelog/CLAUDE.md)
    add_test(NAME BagiChangelogCheck
        COMMAND ${Python3_EXECUTABLE} ${BAGI_ENGINE_DIR}/tools/changelog/changelog.py check --root ${BAGI_ENGINE_DIR})
    # the pages of docs/guide/ against the tree: snippets are excerpts of real files, commands and paths exist, links resolve (tools/docs/CLAUDE.md); cheap, so in the everyday run
    add_test(NAME BagiGuideCheck
        COMMAND ${Python3_EXECUTABLE} ${BAGI_ENGINE_DIR}/tools/docs/check_guide.py --root ${BAGI_ENGINE_DIR})
    # in the everyday run too: a commit made outside the todo loop (a deploy's copy) runs no other check of the CLAUDE.md sizes
    add_test(NAME BagiDocBudget
        COMMAND ${Python3_EXECUTABLE} ${BAGI_ENGINE_DIR}/CI/scripts/check_doc_budget.py --root ${BAGI_ENGINE_DIR})
    # every id of EditorCommandIds is a BE_EDITOR_COMMAND with a CATEGORY that names an EditorCommandCategory (CI/scripts/check_editor_commands.py); the generator
    # stops the configure on a marker it cannot read, this closes what it cannot see: a constant declared the old way
    add_test(NAME BagiEditorCommands
        COMMAND ${Python3_EXECUTABLE} ${BAGI_ENGINE_DIR}/CI/scripts/check_editor_commands.py --root ${BAGI_ENGINE_DIR})
    # a public method of a component with no marker is one a script lacks by oversight; in the everyday run, so it is seen by whoever adds the method
    add_test(NAME BagiComponentApi
        COMMAND ${Python3_EXECUTABLE} ${BAGI_ENGINE_DIR}/CI/scripts/check_component_api.py --root ${BAGI_ENGINE_DIR})
    # a component nobody said anything about for the inspector's writes and the state dump goes stale or loses state in silence
    add_test(NAME BagiComponentRules
        COMMAND ${Python3_EXECUTABLE} ${BAGI_ENGINE_DIR}/CI/scripts/check_component_rules.py --root ${BAGI_ENGINE_DIR})
    # the MCP input of the remote gateway is untrusted: mutated requests into its app (tools/agentremote/CLAUDE.md, "Fuzzing"); 77 without `mcp`
    add_test(NAME BagiAgentRemoteFuzz
        COMMAND ${Python3_EXECUTABLE} ${BAGI_ENGINE_DIR}/tools/agentremote/tests/agentremote_fuzz.py)
    set_tests_properties(BagiAgentRemoteFuzz PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 600)
    # assets/mcp/editor.json, what the editor's own MCP server serves, is what the Python tool definitions say (tools/control/CLAUDE.md); 77 without `mcp`.
    # The bounds of the guide's recipes are checked first, so they fail here also without `mcp`
    add_test(NAME BagiMcpExport
        COMMAND ${Python3_EXECUTABLE} ${BAGI_ENGINE_DIR}/tools/control/export_mcp.py --check)
    set_tests_properties(BagiMcpExport PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 600)
    # the script that starts an app and its template, over a small local engine repository: no network, no build (tools/newapp/new_app.py)
    add_test(NAME BagiNewAppScript
        COMMAND ${Python3_EXECUTABLE} -m unittest discover -v -s ${BAGI_ENGINE_DIR}/tools/newapp/tests -p test_*.py)
    set_tests_properties(BagiNewAppScript PROPERTIES TIMEOUT 600)
    # the Python side of the web build and its deploys; what needs cmake, ninja, node or a browser skips itself without it (tools/web/CLAUDE.md, "Tests")
    add_test(NAME BagiWebToolsScript
        COMMAND ${Python3_EXECUTABLE} -m unittest discover -v -s ${BAGI_ENGINE_DIR}/tools/web/tests -p test_*.py)
    set_tests_properties(BagiWebToolsScript PROPERTIES TIMEOUT 1800)  # minutes on Windows beside the other tests: only a hang may end it
    # the tool that reads what Telemetry sent, against a fake receiver on the loopback (tools/telemetry)
    add_test(NAME BagiTelemetryTool
        COMMAND ${Python3_EXECUTABLE} -m unittest discover -v -s ${BAGI_ENGINE_DIR}/tools/telemetry/tests -p test_*.py)
    set_tests_properties(BagiTelemetryTool PROPERTIES TIMEOUT 600)
    # the app of that template from nothing, built and tested: a second build of the engine, which takes every core and only
    # the full run affords; a sanitizer, fuzz, coverage, profiler or single-thread run would build a plain Debug app all the same
    if(NOT BE_SANITIZERS AND NOT ENGINE_COVERAGE AND NOT ENGINE_PROFILER AND NOT ENGINE_SINGLE_THREAD)
        add_test(NAME BagiNewAppBuild COMMAND ${Python3_EXECUTABLE} ${BAGI_ENGINE_DIR}/tools/newapp/tests/build_app_test.py)
        set_tests_properties(BagiNewAppBuild PROPERTIES LABELS extended RUN_SERIAL TRUE SKIP_RETURN_CODE 77 TIMEOUT 1800)
    endif()
    # the gtest pages of the two renderers of a browser, built with Emscripten and run in a headless Chromium: a web build of its own,
    # so only the full run affords it, once; 77 without the SDK or the web venv, while a failed cook or build of a page is a failure
    if(NOT BE_SANITIZERS AND NOT ENGINE_COVERAGE AND NOT ENGINE_PROFILER AND NOT ENGINE_SINGLE_THREAD)
        foreach(_PAGE_API WebGl WebGpu)
            string(TOLOWER ${_PAGE_API} _PAGE_API_NAME)
            add_test(NAME Bagi${_PAGE_API}PageTests
                COMMAND ${Python3_EXECUTABLE} ${BAGI_ENGINE_DIR}/tools/web/tests/web_pages_check.py --api ${_PAGE_API_NAME}
                    --build ${CMAKE_BINARY_DIR} --cmake ${CMAKE_COMMAND})
            # RUN_SERIAL: the builds take every core; only a hang may end it
            set_tests_properties(Bagi${_PAGE_API}PageTests PROPERTIES LABELS extended RUN_SERIAL TRUE SKIP_RETURN_CODE 77 TIMEOUT 3600)
        endforeach()
    endif()
    # a quoted include is allowed only for a source file's own header; every other include is <...> from an include root
    add_test(NAME BagiIncludeStyle
        COMMAND ${Python3_EXECUTABLE} ${BAGI_ENGINE_DIR}/CI/scripts/check_includes.py --root ${BAGI_ENGINE_DIR})
    # the constants rules of PoolString/CLAUDE.md, "Constants in code" (no literal in Intern/Find, one place per text, at most two loose
    # "x"_intern per file, none in a header): CI/scripts/check_pool_strings.py; the allowlist rows each carry a reason and a stale one fails
    add_test(NAME BagiPoolStrings
        COMMAND ${Python3_EXECUTABLE} ${BAGI_ENGINE_DIR}/CI/scripts/check_pool_strings.py --root ${BAGI_ENGINE_DIR}
            --allowlist ${BAGI_ENGINE_DIR}/CI/pool_strings_allowlist.txt)
    # the names the rename of "game" (the product) to "app" removed do not come back, a merge of an older branch included: CI/scripts/check_removed_names.py
    add_test(NAME BagiRemovedNames
        COMMAND ${Python3_EXECUTABLE} ${BAGI_ENGINE_DIR}/CI/scripts/check_removed_names.py --root ${BAGI_ENGINE_DIR})
    # Python names the encoding of every pipe and file it reads as text: CI/scripts/check_text_encoding.py
    add_test(NAME BagiTextEncoding
        COMMAND ${Python3_EXECUTABLE} ${BAGI_ENGINE_DIR}/CI/scripts/check_text_encoding.py --root ${BAGI_ENGINE_DIR})
    # the type rules of BECore/Types/CLAUDE.md as a check (raw std::/eastl:: types, allocating calls: CI/scripts/check_types.py).
    # The engine still holds lines that other entries own (file streams, directory iterators, ...), so the check has a baseline,
    # CI/types_baseline.txt: it only shrinks, a fix removes its lines, and a new hit or a line that is gone fails the test.
    add_test(NAME BagiTypesCheck
        COMMAND ${Python3_EXECUTABLE} ${BAGI_ENGINE_DIR}/CI/scripts/check_types.py --root ${BAGI_ENGINE_DIR}
            --baseline ${BAGI_ENGINE_DIR}/CI/types_baseline.txt)
    # no LOG_X(Format(...)) / LOG_X("..."_format(...)) is left: LOG_X("x {}", v) is the form (the family `log` of tools/codemod, which also does the migration).
    add_test(NAME BagiLogCalls
        COMMAND ${Python3_EXECUTABLE} ${BAGI_ENGINE_DIR}/tools/codemod/codemod.py --root ${BAGI_ENGINE_DIR} --family log --fail-on-change)
    # every header compiles alone (no PCH), and any header that does not fails the test: there is no baseline (CI/scripts/check_headers.py).
    # A fragment by design would be an --exclude here, with its reason in a comment above it; there is none.
    # RmlUiHost is compiled only with ENGINE_UI_RMLUI, so a build without it has no flags for its headers and the check leaves them out;
    # with the option (macos-rmlui-debug) the same test checks them. The same for SdlGpu and ENGINE_WITH_SDL_GPU, for WebGl and
    # ENGINE_WITH_WEBGL and for WebGpu and ENGINE_WITH_WEBGPU, which no desktop build has.
    # 4 compiles at once, so no RUN_SERIAL (it would stop the other slots while it waits and runs).
    set(HEADERS_STANDALONE_EXCLUDE)
    if(NOT ENGINE_UI_RMLUI)
        set(HEADERS_STANDALONE_EXCLUDE --exclude src/Modules/RmlUiHost --exclude tests/RmlUiHost)
    endif()
    if(NOT ENGINE_WITH_SDL_GPU)
        list(APPEND HEADERS_STANDALONE_EXCLUDE --exclude src/Modules/SdlGpu --exclude tests/SdlGpu)
    endif()
    if(NOT ENGINE_WITH_WEBGL)
        list(APPEND HEADERS_STANDALONE_EXCLUDE --exclude src/Modules/WebGl --exclude tests/WebGl)
    endif()
    if(NOT ENGINE_WITH_WEBGPU)
        list(APPEND HEADERS_STANDALONE_EXCLUDE --exclude src/Modules/WebGpu --exclude tests/WebGpu)
    endif()
    # the editor's widget folders, whose sources a build without the editor leaves out (src/CMakeLists.txt), and the test headers over them: these
    # use editor-only types
    if(NOT BE_EDITOR_ENABLED)
        string(REPLACE "|" ";" HEADERS_STANDALONE_EDITOR_FOLDERS "${BE_EDITOR_WIDGET_FOLDERS}")
        foreach(WIDGET_FOLDER IN LISTS HEADERS_STANDALONE_EDITOR_FOLDERS)
            list(APPEND HEADERS_STANDALONE_EXCLUDE --exclude src/Widgets/${WIDGET_FOLDER})
        endforeach()
        foreach(HEADER IN LISTS EDITOR_ONLY_TEST_HEADERS)
            cmake_path(RELATIVE_PATH HEADER BASE_DIRECTORY "${BAGI_ENGINE_DIR}")
            list(APPEND HEADERS_STANDALONE_EXCLUDE --exclude "${HEADER}")
        endforeach()
    endif()
    add_test(NAME BagiHeadersStandalone
        COMMAND ${Python3_EXECUTABLE} ${BAGI_ENGINE_DIR}/CI/scripts/check_headers.py --root ${BAGI_ENGINE_DIR} --build ${CMAKE_BINARY_DIR}
            ${HEADERS_STANDALONE_EXCLUDE} --jobs 4)
    set_tests_properties(BagiHeadersStandalone PROPERTIES
        SKIP_RETURN_CODE 77
        TIMEOUT 3600)  # it compiles every header beside the other tests: only a hang may end it
    # tools/tables: the generated configs of the tool's own fixtures are the files their generator wrote; it also runs be_add_app_tables_check
    # (cmake/BagiEngine.cmake), the entry point a game's CI calls
    be_add_app_tables_check(NAME BagiTablesCheckHeroes
        MANIFEST ${BAGI_ENGINE_DIR}/tools/tables/tests/fixtures/manifest.json
        OUT_DIR ${BAGI_ENGINE_DIR}/tools/tables/tests/fixtures/expected
        CSV_DIR ${BAGI_ENGINE_DIR}/tools/tables/tests/fixtures/csv
        SCHEMA ${BAGI_ENGINE_DIR}/tools/tables/tests/fixtures/schema.json)
    be_add_app_tables_check(NAME BagiTablesCheckRoster
        MANIFEST ${BAGI_ENGINE_DIR}/tools/tables/tests/fixtures/roster/manifest.json
        OUT_DIR ${BAGI_ENGINE_DIR}/tools/tables/tests/fixtures/roster/expected
        CSV_DIR ${BAGI_ENGINE_DIR}/tools/tables/tests/fixtures/roster/csv
        SCHEMA ${BAGI_ENGINE_DIR}/tools/tables/tests/fixtures/schema.json)
    # tools/skeleton: each hand-written export converts to its expected file, which SkeletonSpineImportTest reads with the engine's loader
    file(GLOB SPINE_FIXTURES CONFIGURE_DEPENDS ${BAGI_ENGINE_DIR}/tools/skeleton/tests/fixtures/*.json)
    foreach(SPINE_FIXTURE IN LISTS SPINE_FIXTURES)
        get_filename_component(SPINE_NAME ${SPINE_FIXTURE} NAME_WE)
        add_test(NAME BagiSpineImport.${SPINE_NAME}
            COMMAND ${Python3_EXECUTABLE} ${BAGI_ENGINE_DIR}/tools/skeleton/spine_import.py ${SPINE_FIXTURE}
                -o ${BAGI_ENGINE_DIR}/tools/skeleton/tests/expected/${SPINE_NAME}.skeleton.xml --check)
    endforeach()
    # The same for the glTF importer; SkeletonGltfImportTest also holds those files to what the engine's model reader makes of the same .glb
    file(GLOB GLTF_FIXTURES CONFIGURE_DEPENDS ${BAGI_ENGINE_DIR}/tools/skeleton/tests/fixtures/*.glb)
    foreach(GLTF_FIXTURE IN LISTS GLTF_FIXTURES)
        get_filename_component(GLTF_NAME ${GLTF_FIXTURE} NAME_WE)
        add_test(NAME BagiGltfImport.${GLTF_NAME}
            COMMAND ${Python3_EXECUTABLE} ${BAGI_ENGINE_DIR}/tools/skeleton/gltf_import.py ${GLTF_FIXTURE}
                -o ${BAGI_ENGINE_DIR}/tools/skeleton/tests/expected/${GLTF_NAME}.skeleton.xml --check)
    endforeach()
    # The committed sample (assets/skeleton/ and the guide example's sprite entries) is what its script builds
    add_test(NAME BagiSkeletonSample
        COMMAND ${Python3_EXECUTABLE} ${BAGI_ENGINE_DIR}/tools/skeleton/make_sample_skeleton.py --check)
    # The hygiene checks read the whole tree and none of them tests behaviour: the full run (<preset>-all) has them, the everyday one does not
    set_tests_properties(BagiThirdPartyNotices BagiIncludeStyle BagiPoolStrings BagiRemovedNames BagiTextEncoding BagiTypesCheck BagiLogCalls BagiHeadersStandalone PROPERTIES LABELS extended)
endif()

# The codec libraries SDL_image loads by name are linked by nothing, so only the export manifest can carry them into a package. The
# definitions hold generator expressions, hence add_test and not a list read here; the manifests are read at test time, their
# targets being added after this folder
if(Python3_FOUND AND TARGET SDL3_image-shared AND NOT ENGINE_TARGET_WEB AND NOT ENGINE_STATIC_SDL AND NOT CMAKE_CONFIGURATION_TYPES)
    get_target_property(SDL_IMAGE_DEFINITIONS SDL3_image-shared COMPILE_DEFINITIONS)
    add_test(NAME BagiExportLibraries
        COMMAND ${Python3_EXECUTABLE} ${BAGI_ENGINE_DIR}/tools/export/tests/manifest_libraries_check.py
            --manifests ${CMAKE_BINARY_DIR}/export --definitions ${SDL_IMAGE_DEFINITIONS})
    set_tests_properties(BagiExportLibraries PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)
endif()

# Non-ASCII paths on the command line of a real program: only Windows hands a program its arguments in another encoding. The control port's lock.
if(WIN32 AND Python3_FOUND AND BE_EDITOR_ENABLED AND ENGINE_WITH_REMOTE_CONTROL AND EXISTS ${BAGI_ENGINE_DIR}/tools/stress/CMakeLists.txt)
    set(NON_ASCII_MIGRATE "")
    if(TARGET BagiMigrate)
        set(NON_ASCII_MIGRATE --migrate $<TARGET_FILE:BagiMigrate>)
    endif()
    add_test(NAME BagiStressNonAsciiPathSmoke
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/Smoke/non_ascii_path_smoke.py --exe $<TARGET_FILE:BagiStress> ${NON_ASCII_MIGRATE})
    set_tests_properties(BagiStressNonAsciiPathSmoke PROPERTIES
        SKIP_RETURN_CODE 77
        TIMEOUT 240
        RESOURCE_LOCK bagi_control_smoke
        LABELS smoke)
endif()

# A real TLS handshake of the platform's backend against local servers: tls_local_check.py starts a Python `ssl` WebSocket echo server
# (fixtures in BECore/Tls/data) and runs TlsLocalEndpointTest of BagiEngineTests with their ports in the environment. Skipped (77) when
# Python has no `ssl`; the cases themselves skip on a platform without a TLS backend. Own port per run (port 0), so it runs beside the others.
if(Python3_FOUND)
    add_test(NAME BagiTlsLocalEndpoint
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/BECore/Tls/tls_local_check.py --exe $<TARGET_FILE:BagiEngineTests>)
    set_tests_properties(BagiTlsLocalEndpoint PROPERTIES
        SKIP_RETURN_CODE 77
        TIMEOUT 120
        LABELS extended)
endif()
