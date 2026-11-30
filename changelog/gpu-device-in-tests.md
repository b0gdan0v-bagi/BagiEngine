# No GPU in tests: 3D frames are checked by hand only, and headless runs lose their path once 2D moves onto IGpuDevice

- Version: 0.31.25
- Entry: gpu-device-in-tests
- Date: 2026-11-30
- Bump: patch

## Added
- The Vulkan device starts without a window (`VulkanDevice::InitializeHeadlessInstance`, `ListGraphicsDevices`, `InitializeHeadlessDevice`, errors as `VulkanDeviceError`), and `VulkanRendererBackend::InitializeOffscreen(width, height, adapter)` renders into an offscreen target whose frame `RequestCapture` reads back. Adapt: nothing.
- The test executable `BagiVulkanTests` (`tests/Vulkan/`) checks 2D frames of the Vulkan backend by their pixels; it skips itself where no Vulkan driver is found (MoltenVK or KosmicKrisp on macOS). Adapt: nothing.

## Changed
- A `--headless` run stays on the SDL software renderer, now as a 2D backend by decision: 3D frames in tests go through the offscreen Vulkan device. Adapt: nothing.
