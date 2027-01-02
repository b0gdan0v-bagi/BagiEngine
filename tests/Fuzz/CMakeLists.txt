# BagiFuzzTargets
# The fuzz targets (one plain function per input kind), the deterministic mutator and the writer of the generated seeds. FuzzCorpusTest
# (tests/BECore) replays the corpus through them in every test run; cmake/BagiFuzz.cmake wraps the same functions in libFuzzer executables.
# tests/Fuzz/CLAUDE.md says how to add a target.

file(GLOB FUZZ_TARGET_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/*.h"
)

add_library(BagiFuzzTargets STATIC ${FUZZ_TARGET_SOURCES})

source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}" PREFIX "Fuzz" FILES ${FUZZ_TARGET_SOURCES})

set_target_properties(BagiFuzzTargets PROPERTIES FOLDER "Tests")

# Reuse PCH from BECoreModule, same as BagiEngineTestSupport.
target_precompile_headers(BagiFuzzTargets REUSE_FROM BECoreModule)
be_force_include_pch(BagiFuzzTargets)

# IMGUI_VULKAN_AVAILABLE must match BECoreModule, otherwise the reused PCH is rejected.
target_compile_definitions(BagiFuzzTargets PRIVATE
    IMGUI_VULKAN_AVAILABLE=1
    REFLECTION_GENERATED=1
)

# The directory above Fuzz/ is public so tests can include <Fuzz/FuzzTargets.h>; ${CMAKE_BINARY_DIR} is for <Generated/*.gen.hpp>.
get_filename_component(TESTS_DIR "${CMAKE_CURRENT_SOURCE_DIR}" DIRECTORY)
target_include_directories(BagiFuzzTargets PUBLIC ${TESTS_DIR} ${CMAKE_BINARY_DIR})

target_link_libraries(BagiFuzzTargets PUBLIC BECoreModule AppsModule LuauHostModule SDLModule)
if(ENGINE_WITH_REMOTE_CONTROL)
    target_link_libraries(BagiFuzzTargets PUBLIC RemoteControlModule RoomsModule RoomStoreModule RoomServerModule)
endif()

# TerminalOutput drives TerminalScreen over libvterm, which only an editor build has (RuntimeModule). The libFuzzer presets build without the
# editor, so there the screen and the library are compiled for the targets themselves.
if(BE_EDITOR_ENABLED)
    target_link_libraries(BagiFuzzTargets PUBLIC RuntimeModule)
else()
    add_subdirectory(${BAGI_ENGINE_DIR}/external/libvterm "${CMAKE_CURRENT_BINARY_DIR}/libvterm")
    target_sources(BagiFuzzTargets PRIVATE ${BAGI_ENGINE_DIR}/src/Widgets/Terminal/TerminalScreen.cpp)
    target_link_libraries(BagiFuzzTargets PUBLIC libvterm)
endif()

# The libFuzzer executables BagiFuzz<Name>, one per target of FuzzTargetList() (name and function as in FuzzTargets.cpp)
if(ENGINE_FUZZ_LIBFUZZER)
    be_add_fuzz_executable(BinaryDeserializer FuzzBinaryDeserializer)
    be_add_fuzz_executable(BinaryContent FuzzBinaryContent)
    be_add_fuzz_executable(XmlDeserializer FuzzXmlDeserializer)
    be_add_fuzz_executable(JsonDeserializer FuzzJsonDeserializer)
    be_add_fuzz_executable(SaveEnvelope FuzzSaveEnvelope)
    be_add_fuzz_executable(SceneNode FuzzSceneNode)
    be_add_fuzz_executable(WebSocketFrame FuzzWebSocketFrame)
    be_add_fuzz_executable(Handshake FuzzHandshake)
    be_add_fuzz_executable(RoomProtocol FuzzRoomProtocol)
    be_add_fuzz_executable(RoomHub FuzzRoomHub)
    be_add_fuzz_executable(ControlRequest FuzzControlRequest)
    be_add_fuzz_executable(McpRequest FuzzMcpRequest)
    be_add_fuzz_executable(HttpResponse FuzzHttpResponse)
    be_add_fuzz_executable(WebUi FuzzWebUi)
    be_add_fuzz_executable(UiTables FuzzUiTables)
    be_add_fuzz_executable(PanelAsset FuzzPanelAsset)
    be_add_fuzz_executable(ClipFile FuzzClipFile)
    be_add_fuzz_executable(UiGeometry FuzzUiGeometry)
    be_add_fuzz_executable(AudioWav FuzzAudioWav)
    be_add_fuzz_executable(AudioFlac FuzzAudioFlac)
    be_add_fuzz_executable(AudioOgg FuzzAudioOgg)
    be_add_fuzz_executable(FontFile FuzzFontFile)
    be_add_fuzz_executable(Glb FuzzGlb)
    be_add_fuzz_executable(JpegSides FuzzJpegSides)
    be_add_fuzz_executable(Skeleton FuzzSkeleton)
    be_add_fuzz_executable(ShaderBinary FuzzShaderBinary)
    be_add_fuzz_executable(ScriptSource FuzzScriptSource)
    be_add_fuzz_executable(ScriptCall FuzzScriptCall)
    be_add_fuzz_executable(XmlText FuzzXmlText)
    be_add_fuzz_executable(CookedTexture FuzzCookedTexture)
    be_add_fuzz_executable(EnvironmentFile FuzzEnvironmentFile)
    be_add_fuzz_executable(RadianceImage FuzzRadianceImage)
    be_add_fuzz_executable(GltfLayout FuzzGltfLayout)
    be_add_fuzz_executable(StateDump FuzzStateDump)
    be_add_fuzz_executable(ScenarioFile FuzzScenarioFile)
    be_add_fuzz_executable(TerminalOutput FuzzTerminalOutput)
    be_add_fuzz_executable(SheetReport FuzzSheetReport)
    be_add_fuzz_executable(FieldFormula FuzzFieldFormula)
endif()
