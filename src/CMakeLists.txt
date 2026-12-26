# Runtime Module CMake Configuration
# Application loop and the widgets (editor UI, only when BE_WITH_EDITOR is on). Every game executable links it with WHOLE_ARCHIVE
# (be_add_app_executable), because widgets register themselves in AbstractFactory<IWidget>
# from static initializers. src/main.cpp is not part of the library: each game executable compiles it.

file(GLOB_RECURSE RUNTIME_MODULE_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/Application/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Application/*.h"
    "${CMAKE_CURRENT_SOURCE_DIR}/Widgets/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Widgets/*.h"
)

# The editor panels are built only with BE_WITH_EDITOR (cmake/BagiEngine.cmake). ImGuiWidget stays: a game may use it in its HUD.
if(NOT BE_EDITOR_ENABLED)
    list(FILTER RUNTIME_MODULE_SOURCES EXCLUDE REGEX "/Widgets/(${BE_EDITOR_WIDGET_FOLDERS})/")
endif()

add_library(RuntimeModule STATIC ${RUNTIME_MODULE_SOURCES})

source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}" PREFIX "Runtime" FILES ${RUNTIME_MODULE_SOURCES})

set_target_properties(RuntimeModule PROPERTIES FOLDER "Modules")

# Reuse PCH from BECoreModule.
target_precompile_headers(RuntimeModule REUSE_FROM BECoreModule)
be_force_include_pch(RuntimeModule)

# Widgets reflection is handled by BECoreModule (src/Widgets is in its scan_dirs); the generated
# headers are reached through ${CMAKE_BINARY_DIR}.
target_include_directories(RuntimeModule PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/Modules
    ${CMAKE_BINARY_DIR}
)

# IMGUI_VULKAN_AVAILABLE must match BECoreModule, otherwise the reused PCH is rejected.
target_compile_definitions(RuntimeModule PRIVATE IMGUI_VULKAN_AVAILABLE=1 REFLECTION_GENERATED=1)

target_link_libraries(RuntimeModule PUBLIC
    BECoreModule
    EventsModule
    TaskSystemModule
    PhysicsModule     # the debug draw's control method and the viewport's switches for it
    LuauHostModule    # the control method that reads scripts again
    AppsModule
    SDLModule
    RoomClientModule  # the WebSocket transport of the control link (Application/ControlLink.h)
)

# The socket server and the Vulkan backend are built only with ENGINE_WITH_REMOTE_CONTROL / ENGINE_WITH_VULKAN
# (cmake/BagiPlatformOptions.cmake)
if(TARGET RemoteControlModule)
    target_link_libraries(RuntimeModule PUBLIC RemoteControlModule)
endif()
if(TARGET VulkanModule)
    target_link_libraries(RuntimeModule PUBLIC VulkanModule)
endif()

# The macOS readings of the editor's status bar (Widgets/EditorLayout/Hardware): IOKit for the IOAccelerator statistics and the SMC,
# CoreFoundation for what they return. BagiEngineTests and the games get them through RuntimeModule.
# The editor's APK export (Widgets/Export) takes RSA from Security and deflate from the system's zlib.
if(APPLE AND BE_EDITOR_ENABLED)
    target_link_libraries(RuntimeModule PUBLIC "-framework IOKit" "-framework CoreFoundation" "-framework Security" z)
endif()

# The chat windows' screen model; no engine header includes vterm.h, so nothing above RuntimeModule needs it
if(BE_EDITOR_ENABLED)
    target_link_libraries(RuntimeModule PRIVATE libvterm)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        # forkpty of the chat windows' PtyProcess (older glibc keeps it in libutil)
        target_link_libraries(RuntimeModule PRIVATE util)
    endif()
endif()
