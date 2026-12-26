# Vulkan and SDL GPU wait for the display

- Version: 1.81.2
- Entry: present-vsync-default
- Date: 2026-12-26
- Bump: patch

## Changed
- A window drawn by `VulkanRendererBackend` or `SdlGpuRendererBackend` presents with FIFO (vsync), so an app and the editor run at the refresh rate of the display. Before, both took MAILBOX where the driver offers it, mostly on Windows, and drew frames nobody saw. `--hidden-window` still does not wait for the display.
