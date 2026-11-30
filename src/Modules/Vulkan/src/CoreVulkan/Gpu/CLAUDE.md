# The GPU objects of the Vulkan backend

The Vulkan side of the generic GPU interface (`BECore/Renderer/Gpu/`; the contract: `.claude/rules/rendering-module.md`, "Generic GPU interface and 3D"). `VulkanGpuResources` owns the buffers, depth textures and pipelines and what they share; the backend exposes no `IGpuDevice` yet.

| File | Holds |
|------|-------|
| `VulkanGpuResources` | the owner: the `Create...` calls of `IGpuDevice`, the set layouts, the render passes, the retire queue |
| `VulkanGpuBuffer`, `VulkanGpuDepthTexture`, `VulkanGpuPipeline` | the resources |
| `VulkanShaderTable` | the shaders of the build and the interface each declares |
| `VulkanGpuRenderPasses` | the render passes of GPU passes, by `VulkanGpuPassKey` |
| `VulkanRetireQueue` | when a released object is destroyed |

## Bindings

| Interface | Vulkan |
|-----------|--------|
| `ConstantsSlot::Frame` | set 0, binding 0, a **dynamic** uniform buffer (vertex and fragment). A shader without the block gets an empty set 0 layout, so the texture sets keep their numbers |
| `ConstantsSlot::Draw` | the push constant range (vertex and fragment) |
| texture slot n | set 1 + n, binding 0, a combined image sampler of the fragment stage |

A texture set layout is `VulkanTexturePipeline`'s own, so the descriptor set a `VulkanTexture` already has binds as it is, with the 2D sampler. A shader has at most `kVulkanMaxTextureSlots` slots (below `kMaxTextureSlots` of the interface): each is a bound set, and a device guarantees only 4. A shader that samples in the vertex stage needs another layout.

## Shader table

A new shader is its `compile_slang_shader` line (`../../../CMakeLists.txt`), a name in `ShaderIds` (`GpuTypes.h`) and a row in `VulkanShaderTable.cpp` that says what the `.slang` file declares: nothing reads the SPIR-V back, so a wrong row shows only as a validation error or a wrong picture. The constant sizes are `sizeof` of the C++ structs the shader mirrors. A pipeline passes only the vertex attributes its shader reads.

## Release

A resource keeps its Vulkan handles in a `VulkanOwnedHandles` member and never destroys them itself: releasing it queues them for the frame slot of the newest frame, and `BeginFrame(slot)`, called after that slot's fence was waited on, destroys them. So a caller may replace a depth texture in the middle of a run without `WaitIdle()`. A frame that began and was not submitted needs the device idle before the next `BeginFrame`, since the fence of its slot proves nothing then.

`Destroy()` (the GPU idle, the `VkDevice` and the texture set layout still alive) destroys the objects of the live resources too, which then read null handles: check them before recording a command. A resource may outlive the backend.

## Render pass compatibility

Vulkan lets a pipeline draw in any pass compatible with the one it was made against: the same attachment formats and samples **and the same subpass dependencies**; load ops and layouts are free. So the dependencies depend only on whether there is a depth attachment, and every variant of one colour format with depth (or without) shares the pipelines. A change that gives one variant a dependency of its own breaks that. The dependencies cover the attachment writes before the pass (the depth writes of another frame into a shared depth texture among them) and the draws, samples and copies of the colour image after it, so those need no barrier. The 2D passes of the backend and of its render targets are a different family: their pipelines are not bound here, nor these there.

A depth texture starts in the undefined layout and a pass with `Load` expects the attachment layout, so a depth texture that no pass has written must not be loaded.
