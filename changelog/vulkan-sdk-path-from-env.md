# The Vulkan SDK of a configure is the one the environment names

- Version: 0.49.6
- Entry: vulkan-sdk-path-from-env
- Date: 2026-12-12
- Bump: patch

## Changed
- The cache value `VULKAN_SDK` defaults to empty, which takes the `VULKAN_SDK` environment variable the SDK's installer sets (Windows: `Lib/vulkan-1.lib` and `Bin/glslc.exe` come from it), instead of the fixed folder `C:/VulkanSDK/1.4.341.1`; a `-D` or `CMakeUserPresets.json` still names another. `README.md` names the Vulkan SDK 1.4.363.0 or newer. Adapt: a build folder configured before keeps the old folder in its cache: configure it once with `-U VULKAN_SDK` (or `--fresh`).
