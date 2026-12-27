# Render and resources: the other errors of the engine review

- Version: 1.86.2
- Entry: bugs-mac1
- Date: 2026-12-27
- Bump: patch

## Changed
- Vulkan: a lost surface is made again with its swapchain, a window minimized at the start gets its swapchain when it has a size, and the windowed start also finds a driver that is only offered as a portability one (MoltenVK).
- Editor on Vulkan and SDL GPU: a floating window shows the picture of this frame, and a new render target is black, not undefined, until something is drawn into it.
- Vulkan and SDL GPU: most failures that repeat every frame are logged once per streak.
- Shaders: a file of an upper layer wins for every `#include`, also one beside the including file; a shader edited while it compiles is not kept in the cache; a tool that did not run is tried again a few times. The shader cache is made anew once.
- Materials, shared meshes and models, and bone attachments are resolved when they change instead of being searched for every frame.
- WebGL: a new buffer holds zeros on GLES too. WebGL and WebGPU shut down the platform part of ImGui at the end.
