# No GPU in tests: 3D frames are checked by hand only, and headless runs lose their path once 2D moves onto IGpuDevice

- Version: 0.32.1
- Entry: gpu-device-in-tests
- Merge: 2
- Date: 2026-12-01
- Bump: patch

## Added
- `VulkanGpuCubePixelTest` (`BagiVulkanTests`) also checks a turned lit cube under a coloured directional and ambient light by its pixels. Adapt: nothing.
