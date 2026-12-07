# Vulkan Renderer Module
# Provides VulkanRendererBackend implementing IRenderer
#
# Uses vendored Vulkan-Headers (external/Vulkan-Headers) for <vulkan/vulkan.h>.
# Links against the vendored Vulkan loader from external/Vulkan-Loader/.
# See external/Vulkan-Loader/README.md for instructions on populating the binaries.
#
# Shaders are compiled to SPIR-V (shaders/*.glsl by glslc; the .slang files of the renderer above the backends by slangc; both from
# VULKAN_SDK or PATH) and then embedded as constexpr uint32_t[] headers (the engine's cmake/BagiShaders.cmake).
# Generated headers land in ${CMAKE_CURRENT_BINARY_DIR}/shaders/.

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

# Link against the Vulkan loader: prefer VULKAN_SDK (e.g. C:/VulkanSDK/1.4.341.1) when set and present, else vendored external/Vulkan-Loader/.
if(WIN32)
    set(_VULKAN_LIB_DIR "")
    if(VULKAN_SDK AND EXISTS "${VULKAN_SDK}/Lib/vulkan-1.lib")
        set(_VULKAN_LIB_DIR "${VULKAN_SDK}/Lib")
    elseif(EXISTS "${VULKAN_LOADER_ROOT}/Windows/Lib/vulkan-1.lib")
        set(_VULKAN_LIB_DIR "${VULKAN_LOADER_ROOT}/Windows/Lib")
    endif()
    if(NOT _VULKAN_LIB_DIR)
        message(FATAL_ERROR
            "Vulkan loader not found. Set VULKAN_SDK (e.g. C:/VulkanSDK/1.4.341.1) or place vulkan-1.lib in external/Vulkan-Loader/Windows/Lib.\n"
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
    target_link_directories(VulkanModule PUBLIC "${VULKAN_LOADER_ROOT}/macOS/lib")
    target_link_libraries(VulkanModule PUBLIC vulkan)
else()
    # Linux and other platforms: fall back to the system Vulkan loader.
    target_link_libraries(VulkanModule PUBLIC vulkan)
endif()

# =============================================================================
# Shader compilation: GLSL / Slang -> SPIR-V -> embedded C++ header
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
        "glslc not found. Set VULKAN_SDK to your Vulkan SDK installation "
        "(e.g. C:/VulkanSDK/1.4.341.1) or ensure glslc is on the system PATH.")
endif()
message(STATUS "VulkanModule: using glslc at '${_GLSLC}'")

set(_SHADER_SRC_DIR  "${CMAKE_CURRENT_SOURCE_DIR}/shaders")
set(_SHADER_BIN_DIR  "${CMAKE_CURRENT_BINARY_DIR}/shaders")
set(_SLANG_SRC_DIR   "${PROJECT_ROOT}/src/Modules/BECore/Renderer/Render3D/Shaders")

file(MAKE_DIRECTORY "${_SHADER_BIN_DIR}")

# <BASE_NAME>_<STAGE>.spv -> <BASE_NAME>_<STAGE>_spv.h
function(embed_spv STAGE BASE_NAME VAR_NAME)
    be_embed_shader(spirv "${_SHADER_BIN_DIR}/${BASE_NAME}_${STAGE}.spv" "${_SHADER_BIN_DIR}/${BASE_NAME}_${STAGE}_spv.h" ${VAR_NAME})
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

# One entry point of <_SLANG_SRC_DIR>/<SLANG_NAME>.slang -> SPV -> C++ header, named as compile_shader names them. Further arguments are
# preprocessor macros to define, for a variant of one source under a BASE_NAME of its own.
function(compile_slang_shader STAGE SLANG_NAME ENTRY BASE_NAME VAR_NAME)
    be_compile_slang(spirv
        SOURCE "${_SLANG_SRC_DIR}/${SLANG_NAME}.slang"
        ENTRY ${ENTRY}
        OUTPUT "${_SHADER_BIN_DIR}/${BASE_NAME}_${STAGE}.spv"
        DEFINES ${ARGN}
        DEPENDS "${_SLANG_SRC_DIR}/ShaderBindings.slangh" "${_SLANG_SRC_DIR}/Skinning.slangh")

    embed_spv(${STAGE} ${BASE_NAME} ${VAR_NAME})
endfunction()

compile_shader(vert imgui kImGuiVertSpv)
compile_slang_shader(vert Lit3D vsMain lit3d kLit3DVertSpv)
compile_slang_shader(frag Lit3D fsMain lit3d kLit3DFragSpv)
compile_slang_shader(vert Lit3D vsMain lit3d_shadowed kLit3DShadowedVertSpv SHADOWED)
compile_slang_shader(frag Lit3D fsMain lit3d_shadowed kLit3DShadowedFragSpv SHADOWED)
compile_slang_shader(vert ShadowDepth3D vsMain shadow_depth3d kShadowDepth3DVertSpv)
compile_slang_shader(vert Lit3D vsMain lit3d_instanced kLit3DInstancedVertSpv INSTANCED)
compile_slang_shader(frag Lit3D fsMain lit3d_instanced kLit3DInstancedFragSpv INSTANCED)
compile_slang_shader(vert Lit3D vsMain lit3d_shadowed_instanced kLit3DShadowedInstancedVertSpv SHADOWED INSTANCED)
compile_slang_shader(frag Lit3D fsMain lit3d_shadowed_instanced kLit3DShadowedInstancedFragSpv SHADOWED INSTANCED)
compile_slang_shader(vert ShadowDepth3D vsMain shadow_depth3d_instanced kShadowDepth3DInstancedVertSpv INSTANCED)
compile_slang_shader(vert Lit3D vsMain lit3d_surface_instanced kLit3DSurfaceInstancedVertSpv SURFACE INSTANCED)
compile_slang_shader(frag Lit3D fsMain lit3d_surface_instanced kLit3DSurfaceInstancedFragSpv SURFACE INSTANCED)
compile_slang_shader(vert Lit3D vsMain lit3d_surface_shadowed_instanced kLit3DSurfaceShadowedInstancedVertSpv SURFACE SHADOWED INSTANCED)
compile_slang_shader(frag Lit3D fsMain lit3d_surface_shadowed_instanced kLit3DSurfaceShadowedInstancedFragSpv SURFACE SHADOWED INSTANCED)
compile_slang_shader(vert Lit3D vsMain lit3d_skinned kLit3DSkinnedVertSpv SKINNED SURFACE INSTANCED)
compile_slang_shader(frag Lit3D fsMain lit3d_skinned kLit3DSkinnedFragSpv SKINNED SURFACE INSTANCED)
compile_slang_shader(vert Lit3D vsMain lit3d_skinned_shadowed kLit3DSkinnedShadowedVertSpv SKINNED SURFACE SHADOWED INSTANCED)
compile_slang_shader(frag Lit3D fsMain lit3d_skinned_shadowed kLit3DSkinnedShadowedFragSpv SKINNED SURFACE SHADOWED INSTANCED)
compile_slang_shader(vert ShadowDepth3D vsMain shadow_depth3d_skinned kShadowDepth3DSkinnedVertSpv SKINNED INSTANCED)
compile_slang_shader(vert Draw2D vsMain draw2d kDraw2DVertSpv)
compile_slang_shader(frag Draw2D fsMain draw2d kDraw2DFragSpv)

add_custom_target(VulkanShaders
    DEPENDS
        "${_SHADER_BIN_DIR}/imgui_vert_spv.h"
        "${_SHADER_BIN_DIR}/lit3d_vert_spv.h"
        "${_SHADER_BIN_DIR}/lit3d_frag_spv.h"
        "${_SHADER_BIN_DIR}/lit3d_shadowed_vert_spv.h"
        "${_SHADER_BIN_DIR}/lit3d_shadowed_frag_spv.h"
        "${_SHADER_BIN_DIR}/shadow_depth3d_vert_spv.h"
        "${_SHADER_BIN_DIR}/lit3d_instanced_vert_spv.h"
        "${_SHADER_BIN_DIR}/lit3d_instanced_frag_spv.h"
        "${_SHADER_BIN_DIR}/lit3d_shadowed_instanced_vert_spv.h"
        "${_SHADER_BIN_DIR}/lit3d_shadowed_instanced_frag_spv.h"
        "${_SHADER_BIN_DIR}/shadow_depth3d_instanced_vert_spv.h"
        "${_SHADER_BIN_DIR}/lit3d_surface_instanced_vert_spv.h"
        "${_SHADER_BIN_DIR}/lit3d_surface_instanced_frag_spv.h"
        "${_SHADER_BIN_DIR}/lit3d_surface_shadowed_instanced_vert_spv.h"
        "${_SHADER_BIN_DIR}/lit3d_surface_shadowed_instanced_frag_spv.h"
        "${_SHADER_BIN_DIR}/lit3d_skinned_vert_spv.h"
        "${_SHADER_BIN_DIR}/lit3d_skinned_frag_spv.h"
        "${_SHADER_BIN_DIR}/lit3d_skinned_shadowed_vert_spv.h"
        "${_SHADER_BIN_DIR}/lit3d_skinned_shadowed_frag_spv.h"
        "${_SHADER_BIN_DIR}/shadow_depth3d_skinned_vert_spv.h"
        "${_SHADER_BIN_DIR}/draw2d_vert_spv.h"
        "${_SHADER_BIN_DIR}/draw2d_frag_spv.h"
)
set_target_properties(VulkanShaders PROPERTIES FOLDER "Modules")
add_dependencies(VulkanModule VulkanShaders)
