# WebGlModule: IRenderer on WebGL 2 / OpenGL ES 3.0 (CLAUDE.md of this folder). Added by cmake/BagiEngine.cmake with ENGINE_WITH_WEBGL, in a web
# or an Android build. It has no shader of its own: the GLSL ES text comes from the ShaderLibrary's cooked `GlslEs` blobs
# (src/Modules/BECore/Renderer/Shader/CLAUDE.md).
be_add_module(WebGl LINK BECoreModule EventsModule SDLModule)
# Emscripten links GL by itself; the NDK's libGLESv3 exports the ES 3.0 functions the module calls directly
if(ANDROID)
    target_link_libraries(WebGlModule PUBLIC GLESv3)
endif()
