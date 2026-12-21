# Vulkan Renderer Module
# Provides VulkanRendererBackend implementing IRenderer
#
# Uses vendored Vulkan-Headers (external/Vulkan-Headers) for <vulkan/vulkan.h>.
# Links against the vendored Vulkan loader from external/Vulkan-Loader/.
# See external/Vulkan-Loader/README.md for instructions on populating the binaries.
#
# The engine's shaders are content the backend reads through ShaderLibrary at run time. The one build step is shaders/imgui.vert.glsl,
# the vertex shader imgui_impl_vulkan takes as it is: glslc (from VULKAN_SDK or PATH) makes SPIR-V of it and cmake/SpvToHeader.cmake embeds
# it as a constexpr uint32_t[] header in ${CMAKE_CURRENT_BINARY_DIR}/shaders/.

get_filename_component(PROJECT_ROOT "${CMAKE_CURRENT_SOURCE_DIR}" DIRECTORY)
get_filename_component(PROJECT_ROOT "${PROJECT_ROOT}" DIRECTORY)
get_filename_component(PROJECT_ROOT "${PROJECT_ROOT}" DIRECTORY)

set(VULKAN_LOADER_ROOT "${PROJECT_ROOT}/external/Vulkan-Loader")

file(GLOB_RECURSE VULKAN_MODULE_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h"
)

add_library(VulkanModule STATIC ${VULKAN_MODULE_SOURCES})

source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}/src" PREFIX "Vulkan" FILES ${VULKAN_MODULE_SOURCES})
set_target_properties(VulkanModule PROPERTIES FOLDER "Modules")

target_precompile_headers(VulkanModule REUSE_FROM BECoreModule)

be_force_include_pch(VulkanModule)

target_include_directories(VulkanModule PUBLIC
    ${PROJECT_ROOT}/src
    ${PROJECT_ROOT}/src/Modules
    ${CMAKE_CURRENT_SOURCE_DIR}/src/CoreVulkan
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    # SDL headers needed for SDL_Window* in device/swapchain
    ${PROJECT_ROOT}/external/SDL/include
    ${CMAKE_BINARY_DIR}
)

# Generated SPIR-V headers (draw2d_vert_spv.h, draw2d_frag_spv.h, ...) land here.
target_include_directories(VulkanModule PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/shaders")

target_link_libraries(VulkanModule PUBLIC
    BECoreModule
    EventsModule
    SDLModule
    Vulkan::Headers
)

# Vulkan loader: Windows prefers VULKAN_SDK (cmake/BagiEngine.cmake) over the vendored external/Vulkan-Loader/. macOS links the vendored file
# that be_deploy_vulkan_loader ships, by full path: its folder has no unversioned libvulkan.dylib for -lvulkan to find.
if(WIN32)
    set(_VULKAN_LIB_DIR "")
    if(VULKAN_SDK AND EXISTS "${VULKAN_SDK}/Lib/vulkan-1.lib")
        set(_VULKAN_LIB_DIR "${VULKAN_SDK}/Lib")
    elseif(EXISTS "${VULKAN_LOADER_ROOT}/Windows/Lib/vulkan-1.lib")
        set(_VULKAN_LIB_DIR "${VULKAN_LOADER_ROOT}/Windows/Lib")
    endif()
    if(NOT _VULKAN_LIB_DIR)
        message(FATAL_ERROR
            "Vulkan loader not found. Install the Vulkan SDK (its installer sets VULKAN_SDK), pass -DVULKAN_SDK=<its folder> or place vulkan-1.lib in external/Vulkan-Loader/Windows/Lib.\n"
            "See external/Vulkan-Loader/README.md for setup instructions.")
    endif()
    target_link_directories(VulkanModule PUBLIC "${_VULKAN_LIB_DIR}")
    target_link_libraries(VulkanModule PUBLIC vulkan-1)
elseif(APPLE)
    set(_VULKAN_DYLIB "${VULKAN_LOADER_ROOT}/macOS/lib/libvulkan.1.dylib")
    if(NOT EXISTS "${_VULKAN_DYLIB}")
        message(FATAL_ERROR
            "Vendored Vulkan loader not found: ${_VULKAN_DYLIB}\n"
            "See external/Vulkan-Loader/README.md for setup instructions.")
    endif()
    target_link_libraries(VulkanModule PUBLIC "${_VULKAN_DYLIB}")
else()
    # Linux and other platforms: fall back to the system Vulkan loader.
    target_link_libraries(VulkanModule PUBLIC vulkan)
endif()

# =============================================================================
# Shader compilation: ImGui's GLSL vertex shader -> SPIR-V -> embedded C++ header. The engine's own shaders are `config/shaders` content that
# ShaderLibrary compiles or loads cooked (Renderer/Shader/CLAUDE.md)
# =============================================================================

# Locate glslc: prefer VULKAN_SDK bin directory, then fall back to system PATH.
# Note: do not pre-set _GLSLC to "" - find_program() treats an already-set variable as "found" and skips the search.
if(WIN32 AND VULKAN_SDK AND EXISTS "${VULKAN_SDK}/Bin/glslc.exe")
    set(_GLSLC "${VULKAN_SDK}/Bin/glslc.exe")
elseif(UNIX AND VULKAN_SDK AND EXISTS "${VULKAN_SDK}/bin/glslc")
    set(_GLSLC "${VULKAN_SDK}/bin/glslc")
else()
    find_program(_GLSLC glslc)
endif()

if(NOT _GLSLC)
    message(FATAL_ERROR
        "glslc not found. Install the Vulkan SDK (its installer sets VULKAN_SDK), pass -DVULKAN_SDK=<its folder> "
        "or put glslc on the PATH.")
endif()
message(STATUS "VulkanModule: using glslc at '${_GLSLC}'")

set(_SHADER_SRC_DIR  "${CMAKE_CURRENT_SOURCE_DIR}/shaders")
set(_SHADER_BIN_DIR  "${CMAKE_CURRENT_BINARY_DIR}/shaders")

file(MAKE_DIRECTORY "${_SHADER_BIN_DIR}")

# <BASE_NAME>_<STAGE>.spv -> <BASE_NAME>_<STAGE>_spv.h
function(embed_spv STAGE BASE_NAME VAR_NAME)
    set(_SPV_FILE "${_SHADER_BIN_DIR}/${BASE_NAME}_${STAGE}.spv")
    set(_SPV_HEADER "${_SHADER_BIN_DIR}/${BASE_NAME}_${STAGE}_spv.h")
    set(_SPV_SCRIPT "${PROJECT_ROOT}/cmake/SpvToHeader.cmake")
    add_custom_command(
        OUTPUT "${_SPV_HEADER}"
        COMMAND "${CMAKE_COMMAND}" "-DINPUT=${_SPV_FILE}" "-DOUTPUT=${_SPV_HEADER}" "-DVAR_NAME=${VAR_NAME}" -P "${_SPV_SCRIPT}"
        DEPENDS "${_SPV_FILE}" "${_SPV_SCRIPT}"
        COMMENT "Generating ${BASE_NAME}_${STAGE}_spv.h"
        VERBATIM
    )
endfunction()

# Helper macro: GLSL -> SPV -> C++ header
# Arguments: STAGE (vert|frag), BASE_NAME (e.g. imgui), VAR_NAME (e.g. kImGuiVertSpv)
macro(compile_shader STAGE BASE_NAME VAR_NAME)
    set(_GLSL_FILE   "${_SHADER_SRC_DIR}/${BASE_NAME}.${STAGE}.glsl")
    set(_SPV_FILE    "${_SHADER_BIN_DIR}/${BASE_NAME}_${STAGE}.spv")

    add_custom_command(
        OUTPUT "${_SPV_FILE}"
        COMMAND "${_GLSLC}" -fshader-stage=${STAGE} "${_GLSL_FILE}" -o "${_SPV_FILE}"
        DEPENDS "${_GLSL_FILE}"
        COMMENT "Compiling ${BASE_NAME}.${STAGE}.glsl -> ${BASE_NAME}_${STAGE}.spv"
        VERBATIM
    )

    embed_spv(${STAGE} ${BASE_NAME} ${VAR_NAME})
endmacro()

compile_shader(vert imgui kImGuiVertSpv)

add_custom_target(VulkanShaders DEPENDS "${_SHADER_BIN_DIR}/imgui_vert_spv.h")
set_target_properties(VulkanShaders PROPERTIES FOLDER "Modules")
add_dependencies(VulkanModule VulkanShaders)
