# Vulkan and SDL GPU: mip levels show right on Intel, and the GPU tests no longer crash under load on Windows

- Version: 1.42.1
- Entry: gpu-tests-segfault-under-load
- Date: 2026-12-25
- Bump: patch

## Changed
- Textures of some widths (258 to 263, 322, 323, 386 to 391 and 1026 to 1031 texels were found) showed wrong smaller mip levels on Intel's Windows driver, on the Vulkan and the SDL GPU backend. Uncompressed textures now also get the colour attachment usage: on Intel devices with Vulkan, on every device of SDL's Vulkan driver with SDL GPU. An app changes nothing.
- On Windows a test executable prints the address, the module and the stack of an unhandled exception on any thread (`tests/Common/CrashReport.h`).
- On Windows the GPU tests hold one Vulkan instance to the end of the process (`KeepVulkanDriversLoaded()`), against rare crashes on threads of the graphics drivers under load.
