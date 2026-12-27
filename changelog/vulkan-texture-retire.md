# Vulkan: a texture is destroyed while the GPU still reads it

- Version: 1.85.9
- Entry: vulkan-texture-retire
- Date: 2026-12-27
- Bump: patch

## Changed
- Vulkan: a texture or a render target may be released at any point of a frame, with no `IRenderer::WaitIdle()` before it: its GPU objects live until the GPU is done with them. Before, a texture reloaded while the scene drew it (Pack in the sprite atlas panel, Accept in Generate) was destroyed under a frame in flight.
- Vulkan: a render target may outlive the renderer, and resizing the editor's viewport no longer waits for the GPU.
