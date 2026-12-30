# Terrain skirts take the shadow of the ground above them, and a captured press always gets its release

- Version: 1.114.1
- Entry: followups-gpu-sdl
- Date: 2026-12-30
- Bump: patch

## Changed
- The walls that close the gaps between terrain chunks take the shadow of their top edge, so the dark wedges at chunk borders are gone. Thin dark lines remain where the level of detail steps. Adapt: a vertex shader of your own that draws terrain chunks normalises the normal, since the foot of such a wall has a longer one (`kWallFootNormalLength`).
- A mouse button pressed while the cursor is captured gets exactly one up when the capture ends.
- A new render target of the WebGL and WebGPU backends is opaque black, as on the others.
- A page keeps drawing after a device reset, and a capture that waits when the web ImGui shuts down is answered.
- A failed present rebuilds the Vulkan swapchain. A surface that cannot be made and frame geometry that cannot grow are logged once, not at every frame.
- A switch between Vulkan pipelines of one layout keeps the bound sets and the Frame block.
- Making or removing the levels of detail of a `.glb` keeps an `asset.extras` that is no object.
