# The GPU backends answer the same call the same way

- Version: 1.92.0
- Entry: backend-copies
- Date: 2026-12-28
- Bump: minor

## Added
- `GpuPassRecorder` holds the rules of the recording calls of `IGpuDevice` for the Vulkan, SDL GPU, WebGL and WebGPU devices and the test double; `GpuOutputState` holds those of the target, clear and capture calls for Vulkan and SDL GPU.

## Changed
- Experimental: `ValidatePipelineDesc()` refuses on every backend a vertex or instance stride or an attribute offset that is no multiple of 4, and a stride above 255 bytes. Before, some backends took such a pipeline and others refused it. An app with a longer vertex splits it or packs its attributes.
- Experimental: a `BlockImage` with sides that are no whole blocks, a wrong level count or a wrong number of bytes makes no texture on any GPU backend. The texture cook writes none of these.
- Vulkan refuses a texture beyond the size limit of the device instead of handing it to the driver.
- `SetRenderTarget()` on Vulkan may be called with a pass already open: it ends that pass and binds the target, as on the other GPU backends.
- A draw without an index or an instance, or under a viewport or scissor without a pixel, is neither recorded nor counted by any GPU backend.
- After a lost device, Vulkan and SDL GPU answer a pending capture with an error, and a new one at once.
