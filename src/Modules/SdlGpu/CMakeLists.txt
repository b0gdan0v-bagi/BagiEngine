# SdlGpuModule: IRenderer on the SDL3 GPU API (CLAUDE.md of this folder). Added by cmake/BagiEngine.cmake with ENGINE_WITH_SDL_GPU.
# Its shaders are content (config/shaders/, read through the ShaderLibrary), so there is no shader step here.
be_add_module(SdlGpu LINK BECoreModule EventsModule SDLModule)
