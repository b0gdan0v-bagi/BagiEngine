# Vulkan Renderer Module
# Provides VulkanRendererBackend implementing IRenderer
#
# Uses vendored Vulkan-Headers (external/Vulkan-Headers) for <vulkan/vulkan.h>.
# Links against the vendored Vulkan loader from external/Vulkan-Loader/.
# See external/Vulkan-Loader/README.md for instructions on populating the binaries.
#
# Shaders are compiled to SPIR-V (shaders/*.glsl by glslc; the .slang files of the renderer above the backends by slangc; both from
# VULKAN_SDK or PATH) and then embedded as constexpr uint32_t[] headers via cmake/SpvToHeader.cmake.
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

# Generated SPIR-V headers (rect_vert_spv.h, rect_frag_spv.h, ...) land here.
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

# slangc, found like glslc
if(WIN32 AND VULKAN_SDK AND EXISTS "${VULKAN_SDK}/Bin/slangc.exe")
    set(_SLANGC "${VULKAN_SDK}/Bin/slangc.exe")
elseif(UNIX AND VULKAN_SDK AND EXISTS "${VULKAN_SDK}/bin/slangc")
    set(_SLANGC "${VULKAN_SDK}/bin/slangc")
else()
    find_program(_SLANGC slangc)
endif()

if(NOT _SLANGC)
    message(FATAL_ERROR
        "slangc not found. Set VULKAN_SDK to your Vulkan SDK installation "
        "(a current SDK carries slangc) or ensure slangc is on the system PATH.")
endif()
message(STATUS "VulkanModule: using slangc at '${_SLANGC}'")

set(_SHADER_SRC_DIR  "${CMAKE_CURRENT_SOURCE_DIR}/shaders")
set(_SHADER_BIN_DIR  "${CMAKE_CURRENT_BINARY_DIR}/shaders")
set(_SPV_TO_HEADER   "${CMAKE_CURRENT_SOURCE_DIR}/cmake/SpvToHeader.cmake")
set(_SLANG_SRC_DIR   "${PROJECT_ROOT}/src/Modules/BECore/Renderer/Render3D/Shaders")

file(MAKE_DIRECTORY "${_SHADER_BIN_DIR}")

# <BASE_NAME>_<STAGE>.spv -> <BASE_NAME>_<STAGE>_spv.h
function(embed_spv STAGE BASE_NAME VAR_NAME)
    set(_SPV_FILE    "${_SHADER_BIN_DIR}/${BASE_NAME}_${STAGE}.spv")
    set(_HEADER_FILE "${_SHADER_BIN_DIR}/${BASE_NAME}_${STAGE}_spv.h")

    add_custom_command(
        OUTPUT "${_HEADER_FILE}"
        COMMAND "${CMAKE_COMMAND}"
            "-DINPUT=${_SPV_FILE}"
            "-DOUTPUT=${_HEADER_FILE}"
            "-DVAR_NAME=${VAR_NAME}"
            -P "${_SPV_TO_HEADER}"
        DEPENDS "${_SPV_FILE}" "${_SPV_TO_HEADER}"
        COMMENT "Generating ${BASE_NAME}_${STAGE}_spv.h"
        VERBATIM
    )
endfunction()

# Helper macro: GLSL -> SPV -> C++ header
# Arguments: STAGE (vert|frag), BASE_NAME (e.g. rect), VAR_NAME (e.g. kRectVertSpv)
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

# One entry point of <_SLANG_SRC_DIR>/<SLANG_NAME>.slang -> SPV -> C++ header, named as compile_shader names them. The entry point says its
# stage itself ([shader("...")]) and is called "main" in the SPIR-V. Further arguments are preprocessor macros to define, for a variant of
# one source under a BASE_NAME of its own.
function(compile_slang_shader STAGE SLANG_NAME ENTRY BASE_NAME VAR_NAME)
    set(_SLANG_FILE "${_SLANG_SRC_DIR}/${SLANG_NAME}.slang")
    set(_SPV_FILE   "${_SHADER_BIN_DIR}/${BASE_NAME}_${STAGE}.spv")
    list(TRANSFORM ARGN PREPEND "-D" OUTPUT_VARIABLE _DEFINES)

    add_custom_command(
        OUTPUT "${_SPV_FILE}"
        COMMAND "${_SLANGC}" "${_SLANG_FILE}" -target spirv -profile spirv_1_3 -matrix-layout-column-major ${_DEFINES}
            -entry ${ENTRY} -o "${_SPV_FILE}"
        DEPENDS "${_SLANG_FILE}"
        COMMENT "Compiling ${SLANG_NAME}.slang (${ENTRY}) -> ${BASE_NAME}_${STAGE}.spv"
        VERBATIM
    )

    embed_spv(${STAGE} ${BASE_NAME} ${VAR_NAME})
endfunction()

compile_shader(vert rect kRectVertSpv)
compile_shader(frag rect kRectFragSpv)
compile_shader(vert texture kTextureVertSpv)
compile_shader(frag texture kTextureFragSpv)
compile_shader(vert geometry kGeometryVertSpv)
compile_shader(frag geometry kGeometryFragSpv)
compile_shader(vert imgui kImGuiVertSpv)
compile_slang_shader(vert Lit3D vsMain lit3d kLit3DVertSpv)
compile_slang_shader(frag Lit3D fsMain lit3d kLit3DFragSpv)
compile_slang_shader(vert Lit3D vsMain lit3d_shadowed kLit3DShadowedVertSpv SHADOWED)
compile_slang_shader(frag Lit3D fsMain lit3d_shadowed kLit3DShadowedFragSpv SHADOWED)
compile_slang_shader(vert ShadowDepth3D vsMain shadow_depth3d kShadowDepth3DVertSpv)

add_custom_target(VulkanShaders
    DEPENDS
        "${_SHADER_BIN_DIR}/rect_vert_spv.h"
        "${_SHADER_BIN_DIR}/rect_frag_spv.h"
        "${_SHADER_BIN_DIR}/texture_vert_spv.h"
        "${_SHADER_BIN_DIR}/texture_frag_spv.h"
        "${_SHADER_BIN_DIR}/geometry_vert_spv.h"
        "${_SHADER_BIN_DIR}/geometry_frag_spv.h"
        "${_SHADER_BIN_DIR}/imgui_vert_spv.h"
        "${_SHADER_BIN_DIR}/lit3d_vert_spv.h"
        "${_SHADER_BIN_DIR}/lit3d_frag_spv.h"
        "${_SHADER_BIN_DIR}/lit3d_shadowed_vert_spv.h"
        "${_SHADER_BIN_DIR}/lit3d_shadowed_frag_spv.h"
        "${_SHADER_BIN_DIR}/shadow_depth3d_vert_spv.h"
)
set_target_properties(VulkanShaders PROPERTIES FOLDER "Modules")
add_dependencies(VulkanModule VulkanShaders)
