# The shared GPU cases of impossible sizes and restarts run on Vulkan too

- Version: 1.92.12
- Entry: vulkan-unchecked-size-after-destroy
- Date: 2026-12-29
- Bump: patch

## Changed
- Vulkan: tests now hold that a texture or a render target over the device's limit is refused, and that a render target may be kept past `Destroy()`: a later start refuses it. 1.92.0 made both so; the three shared GPU cases that skipped Vulkan run there now.
