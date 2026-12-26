# WebGpuModule: the renderer on WebGPU (CLAUDE.md of this folder). Added by cmake/BagiEngine.cmake with ENGINE_WITH_WEBGPU, in a web build.
# The API is emdawnwebgpu, a port that emcc downloads at the first build and checks against its pinned hash (THIRD_PARTY_NOTICES.md)
be_add_module(WebGpu LINK BECoreModule EventsModule SDLModule)
# PUBLIC: whoever includes the module's headers includes <webgpu/webgpu.h> of the port, and the link takes its JavaScript library
target_compile_options(WebGpuModule PUBLIC --use-port=emdawnwebgpu)
target_link_options(WebGpuModule PUBLIC --use-port=emdawnwebgpu)
