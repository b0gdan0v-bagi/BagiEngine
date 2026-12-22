# macOS links the vendored Vulkan loader by full path

- Version: 0.67.2
- Entry: ci-macos-vulkan-link
- Date: 2026-12-22
- Bump: patch

## Changed
- On macOS `VulkanModule` links the vendored `libvulkan.1.dylib` by its full path instead of `-lvulkan`, so a machine without an unversioned `libvulkan.dylib` (the CI runner) links. Adapt: nothing.
