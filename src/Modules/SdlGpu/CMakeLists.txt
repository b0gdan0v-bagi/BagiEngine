# SdlGpuModule: IRenderer on the SDL3 GPU API (CLAUDE.md of this folder). Added by cmake/BagiEngine.cmake with ENGINE_WITH_SDL_GPU.
be_add_module(SdlGpu LINK BECoreModule EventsModule SDLModule)

# The shaders in the forms SDL takes, embedded into headers of the build folder: SPIR-V in SDL's binding layout and of version 1.0 (SDL's
# Vulkan driver makes a Vulkan 1.0 instance), and on Apple the Metal source SDL compiles at run time (.claude/rules/cmake-rules.md,
# "Shaders")
set(_SHADER_BIN_DIR "${CMAKE_CURRENT_BINARY_DIR}/shaders")
set(_SLANG_SRC_DIR "${BAGI_ENGINE_DIR}/src/Modules/BECore/Renderer/Render3D/Shaders")
set(_SHADER_HEADERS "")
file(MAKE_DIRECTORY "${_SHADER_BIN_DIR}")

# One entry point of the .slang file SOURCE -> sdl_<BASE_NAME>_<STAGE>_spv.h with kSdl<VAR_STEM>Spv, and on Apple
# sdl_<BASE_NAME>_<STAGE>_msl.h with kSdl<VAR_STEM>Msl. Further arguments are macros to define.
function(compile_sdl_shader STAGE SOURCE ENTRY BASE_NAME VAR_STEM)
    if(STAGE STREQUAL "vert")
        set(_BINDINGS BAGI_SDL_VERTEX)
    else()
        set(_BINDINGS BAGI_SDL_FRAGMENT)
    endif()
    set(_STEM "${_SHADER_BIN_DIR}/sdl_${BASE_NAME}_${STAGE}")
    set(_INCLUDED "${_SLANG_SRC_DIR}/ShaderBindings.slangh" "${_SLANG_SRC_DIR}/Skinning.slangh")

    be_compile_slang(spirv SOURCE "${SOURCE}" ENTRY ${ENTRY} OUTPUT "${_STEM}.spv" PROFILE spirv_1_0 DEFINES ${_BINDINGS} ${ARGN}
        DEPENDS "${_INCLUDED}")
    be_embed_shader(spirv "${_STEM}.spv" "${_STEM}_spv.h" kSdl${VAR_STEM}Spv)
    list(APPEND _SHADER_HEADERS "${_STEM}_spv.h")

    if(APPLE)
        be_compile_slang(metal SOURCE "${SOURCE}" ENTRY ${ENTRY} OUTPUT "${_STEM}.metal" DEFINES ${ARGN} DEPENDS "${_INCLUDED}")
        be_embed_shader(metal "${_STEM}.metal" "${_STEM}_msl.h" kSdl${VAR_STEM}Msl)
        list(APPEND _SHADER_HEADERS "${_STEM}_msl.h")
    endif()
    set(_SHADER_HEADERS "${_SHADER_HEADERS}" PARENT_SCOPE)
endfunction()

compile_sdl_shader(vert "${_SLANG_SRC_DIR}/Lit3D.slang" vsMain lit3d Lit3DVert)
compile_sdl_shader(frag "${_SLANG_SRC_DIR}/Lit3D.slang" fsMain lit3d Lit3DFrag)
compile_sdl_shader(vert "${_SLANG_SRC_DIR}/Lit3D.slang" vsMain lit3d_shadowed Lit3DShadowedVert SHADOWED)
compile_sdl_shader(frag "${_SLANG_SRC_DIR}/Lit3D.slang" fsMain lit3d_shadowed Lit3DShadowedFrag SHADOWED)
compile_sdl_shader(vert "${_SLANG_SRC_DIR}/ShadowDepth3D.slang" vsMain shadow_depth3d ShadowDepth3DVert)
compile_sdl_shader(vert "${_SLANG_SRC_DIR}/Lit3D.slang" vsMain lit3d_instanced Lit3DInstancedVert INSTANCED)
compile_sdl_shader(frag "${_SLANG_SRC_DIR}/Lit3D.slang" fsMain lit3d_instanced Lit3DInstancedFrag INSTANCED)
compile_sdl_shader(vert "${_SLANG_SRC_DIR}/Lit3D.slang" vsMain lit3d_shadowed_instanced Lit3DShadowedInstancedVert SHADOWED INSTANCED)
compile_sdl_shader(frag "${_SLANG_SRC_DIR}/Lit3D.slang" fsMain lit3d_shadowed_instanced Lit3DShadowedInstancedFrag SHADOWED INSTANCED)
compile_sdl_shader(vert "${_SLANG_SRC_DIR}/ShadowDepth3D.slang" vsMain shadow_depth3d_instanced ShadowDepth3DInstancedVert INSTANCED)
compile_sdl_shader(vert "${_SLANG_SRC_DIR}/Lit3D.slang" vsMain lit3d_surface_instanced Lit3DSurfaceInstancedVert SURFACE INSTANCED)
compile_sdl_shader(frag "${_SLANG_SRC_DIR}/Lit3D.slang" fsMain lit3d_surface_instanced Lit3DSurfaceInstancedFrag SURFACE INSTANCED)
compile_sdl_shader(vert "${_SLANG_SRC_DIR}/Lit3D.slang" vsMain lit3d_surface_shadowed_instanced Lit3DSurfaceShadowedInstancedVert SURFACE SHADOWED INSTANCED)
compile_sdl_shader(frag "${_SLANG_SRC_DIR}/Lit3D.slang" fsMain lit3d_surface_shadowed_instanced Lit3DSurfaceShadowedInstancedFrag SURFACE SHADOWED INSTANCED)
compile_sdl_shader(vert "${_SLANG_SRC_DIR}/Lit3D.slang" vsMain lit3d_skinned Lit3DSkinnedVert SKINNED SURFACE INSTANCED)
compile_sdl_shader(frag "${_SLANG_SRC_DIR}/Lit3D.slang" fsMain lit3d_skinned Lit3DSkinnedFrag SKINNED SURFACE INSTANCED)
compile_sdl_shader(vert "${_SLANG_SRC_DIR}/Lit3D.slang" vsMain lit3d_skinned_shadowed Lit3DSkinnedShadowedVert SKINNED SURFACE SHADOWED INSTANCED)
compile_sdl_shader(frag "${_SLANG_SRC_DIR}/Lit3D.slang" fsMain lit3d_skinned_shadowed Lit3DSkinnedShadowedFrag SKINNED SURFACE SHADOWED INSTANCED)
compile_sdl_shader(vert "${_SLANG_SRC_DIR}/ShadowDepth3D.slang" vsMain shadow_depth3d_skinned ShadowDepth3DSkinnedVert SKINNED INSTANCED)
compile_sdl_shader(vert "${_SLANG_SRC_DIR}/Draw2D.slang" vsMain draw2d Draw2DVert)
compile_sdl_shader(frag "${_SLANG_SRC_DIR}/Draw2D.slang" fsMain draw2d Draw2DFrag)
compile_sdl_shader(frag "${CMAKE_CURRENT_SOURCE_DIR}/shaders/EmptyFragment.slang" fsMain empty EmptyFrag)
compile_sdl_shader(vert "${CMAKE_CURRENT_SOURCE_DIR}/shaders/ImGui.slang" vsMain imgui ImGuiVert)
compile_sdl_shader(frag "${CMAKE_CURRENT_SOURCE_DIR}/shaders/ImGui.slang" fsMain imgui ImGuiFrag)

add_custom_target(SdlGpuShaders DEPENDS ${_SHADER_HEADERS})
set_target_properties(SdlGpuShaders PROPERTIES FOLDER "Modules")
add_dependencies(SdlGpuModule SdlGpuShaders)
target_include_directories(SdlGpuModule PRIVATE "${_SHADER_BIN_DIR}")
