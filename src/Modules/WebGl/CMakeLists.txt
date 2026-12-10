# WebGlModule: IRenderer on WebGL 2 / OpenGL ES 3.0 (CLAUDE.md of this folder). Added by cmake/BagiEngine.cmake with ENGINE_WITH_WEBGL, in a web
# or an Android build.
be_add_module(WebGl LINK BECoreModule EventsModule SDLModule)
# Emscripten links GL by itself; the NDK's libGLESv3 exports the ES 3.0 functions the module calls directly
if(ANDROID)
    target_link_libraries(WebGlModule PUBLIC GLESv3)
endif()

# The texels of a row of the texture that stands in for the storage buffer, one number for the shader and for who fills the texture. A WebGL 2
# context takes a texture at least this wide
set(_STORAGE_ROW_TEXELS 1024)
target_compile_definitions(WebGlModule PUBLIC BAGI_STORAGE_ROW_TEXELS=${_STORAGE_ROW_TEXELS})

# The shaders as GLSL ES 3.00, embedded into headers of the build folder: slangc writes SPIR-V in the layout of BAGI_UNIFORM_DRAW,
# spirv-cross translates it (.claude/rules/cmake-rules.md, "Shaders")
set(_SHADER_BIN_DIR "${CMAKE_CURRENT_BINARY_DIR}/shaders")
set(_SLANG_SRC_DIR "${BAGI_ENGINE_DIR}/src/Modules/BECore/Renderer/Render3D/Shaders")
# ImGui's shader and the empty fragment shader are the SDL GPU module's: compiled from there, so there is one source of each
set(_SDL_GPU_SHADER_DIR "${BAGI_ENGINE_DIR}/src/Modules/SdlGpu/shaders")
set(_SHADER_HEADERS "")
file(MAKE_DIRECTORY "${_SHADER_BIN_DIR}")

# One entry point of the .slang file SOURCE -> glsl_<BASE_NAME>_<STAGE>.h with kWebGl<VAR_STEM>. Further arguments are macros to define.
function(compile_webgl_shader STAGE SOURCE ENTRY BASE_NAME VAR_STEM)
    set(_STEM "${_SHADER_BIN_DIR}/glsl_${BASE_NAME}_${STAGE}")

    be_compile_slang(spirv SOURCE "${SOURCE}" ENTRY ${ENTRY} OUTPUT "${_STEM}.spv" PROFILE spirv_1_0 DEFINES BAGI_UNIFORM_DRAW ${ARGN}
        DEPENDS "${_SLANG_SRC_DIR}/ShaderBindings.slangh" "${_SLANG_SRC_DIR}/Skinning.slangh")
    be_translate_glsl_es(${STAGE} "${_STEM}.spv" "${_STEM}.glsl")
    be_embed_shader(glsl "${_STEM}.glsl" "${_STEM}.h" kWebGl${VAR_STEM})
    list(APPEND _SHADER_HEADERS "${_STEM}.h")
    set(_SHADER_HEADERS "${_SHADER_HEADERS}" PARENT_SCOPE)
endfunction()

# GLSL ES 3.00 has no storage buffers: the joint matrices come through a texture (Skinning.slangh)
set(_SKINNED SKINNED BAGI_STORAGE_TEXTURE BAGI_STORAGE_ROW_TEXELS=${_STORAGE_ROW_TEXELS})

compile_webgl_shader(vert "${_SLANG_SRC_DIR}/Lit3D.slang" vsMain lit3d Lit3DVert)
compile_webgl_shader(frag "${_SLANG_SRC_DIR}/Lit3D.slang" fsMain lit3d Lit3DFrag)
compile_webgl_shader(vert "${_SLANG_SRC_DIR}/Lit3D.slang" vsMain lit3d_shadowed Lit3DShadowedVert SHADOWED)
compile_webgl_shader(frag "${_SLANG_SRC_DIR}/Lit3D.slang" fsMain lit3d_shadowed Lit3DShadowedFrag SHADOWED)
compile_webgl_shader(vert "${_SLANG_SRC_DIR}/ShadowDepth3D.slang" vsMain shadow_depth3d ShadowDepth3DVert)
compile_webgl_shader(vert "${_SLANG_SRC_DIR}/Lit3D.slang" vsMain lit3d_instanced Lit3DInstancedVert INSTANCED)
compile_webgl_shader(frag "${_SLANG_SRC_DIR}/Lit3D.slang" fsMain lit3d_instanced Lit3DInstancedFrag INSTANCED)
compile_webgl_shader(vert "${_SLANG_SRC_DIR}/Lit3D.slang" vsMain lit3d_shadowed_instanced Lit3DShadowedInstancedVert SHADOWED INSTANCED)
compile_webgl_shader(frag "${_SLANG_SRC_DIR}/Lit3D.slang" fsMain lit3d_shadowed_instanced Lit3DShadowedInstancedFrag SHADOWED INSTANCED)
compile_webgl_shader(vert "${_SLANG_SRC_DIR}/ShadowDepth3D.slang" vsMain shadow_depth3d_instanced ShadowDepth3DInstancedVert INSTANCED)
compile_webgl_shader(vert "${_SLANG_SRC_DIR}/Lit3D.slang" vsMain lit3d_surface_instanced Lit3DSurfaceInstancedVert SURFACE INSTANCED)
compile_webgl_shader(frag "${_SLANG_SRC_DIR}/Lit3D.slang" fsMain lit3d_surface_instanced Lit3DSurfaceInstancedFrag SURFACE INSTANCED)
compile_webgl_shader(vert "${_SLANG_SRC_DIR}/Lit3D.slang" vsMain lit3d_surface_shadowed_instanced Lit3DSurfaceShadowedInstancedVert SURFACE SHADOWED INSTANCED)
compile_webgl_shader(frag "${_SLANG_SRC_DIR}/Lit3D.slang" fsMain lit3d_surface_shadowed_instanced Lit3DSurfaceShadowedInstancedFrag SURFACE SHADOWED INSTANCED)
compile_webgl_shader(vert "${_SLANG_SRC_DIR}/Lit3D.slang" vsMain lit3d_skinned Lit3DSkinnedVert ${_SKINNED} SURFACE INSTANCED)
compile_webgl_shader(frag "${_SLANG_SRC_DIR}/Lit3D.slang" fsMain lit3d_skinned Lit3DSkinnedFrag ${_SKINNED} SURFACE INSTANCED)
compile_webgl_shader(vert "${_SLANG_SRC_DIR}/Lit3D.slang" vsMain lit3d_skinned_shadowed Lit3DSkinnedShadowedVert ${_SKINNED} SURFACE SHADOWED INSTANCED)
compile_webgl_shader(frag "${_SLANG_SRC_DIR}/Lit3D.slang" fsMain lit3d_skinned_shadowed Lit3DSkinnedShadowedFrag ${_SKINNED} SURFACE SHADOWED INSTANCED)
compile_webgl_shader(vert "${_SLANG_SRC_DIR}/ShadowDepth3D.slang" vsMain shadow_depth3d_skinned ShadowDepth3DSkinnedVert ${_SKINNED} INSTANCED)
compile_webgl_shader(vert "${_SLANG_SRC_DIR}/Draw2D.slang" vsMain draw2d Draw2DVert)
compile_webgl_shader(frag "${_SLANG_SRC_DIR}/Draw2D.slang" fsMain draw2d Draw2DFrag)
compile_webgl_shader(frag "${_SDL_GPU_SHADER_DIR}/EmptyFragment.slang" fsMain empty EmptyFrag)
compile_webgl_shader(vert "${_SDL_GPU_SHADER_DIR}/ImGui.slang" vsMain imgui ImGuiVert)
compile_webgl_shader(frag "${_SDL_GPU_SHADER_DIR}/ImGui.slang" fsMain imgui ImGuiFrag)

add_custom_target(WebGlShaders DEPENDS ${_SHADER_HEADERS})
set_target_properties(WebGlShaders PROPERTIES FOLDER "Modules")
add_dependencies(WebGlModule WebGlShaders)
target_include_directories(WebGlModule PRIVATE "${_SHADER_BIN_DIR}")
