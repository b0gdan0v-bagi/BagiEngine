# The GPU objects of the Vulkan backend

The Vulkan side of the generic GPU interface (`BECore/Renderer/Gpu/`; the contract: `.claude/rules/rendering-module.md`, "Generic GPU interface and 3D"). `VulkanRendererBackend` has a `VulkanGpuDevice` (`GetGpuDevice()`), which owns the resources (`VulkanGpuResources`) and records the passes and the 2D draws.

| File | Holds |
|------|-------|
| `VulkanGpuDevice` | `IGpuDevice`: the recording of passes (its rules: `GpuPassRecorder`, `BECore/Renderer/Gpu/`) |
| `VulkanGpuResources` | the owner: the `Create...` calls of `IGpuDevice`, the set layouts, the sampler of depth textures, the render passes, the framebuffers, the retire queue |
| `VulkanGpuBuffer`, `VulkanGpuDepthTexture`, `VulkanGpuPipeline` | the resources |
| `VulkanShaderTable` | the SPIR-V of the shaders of the build (what each declares: `Render3D/ShaderInterface`) |
| `VulkanGpuRenderPasses` | every render pass of the backend, the 2D ones too, by `VulkanGpuPassKey` |
| `VulkanGpuFramebuffers` | the framebuffers of GPU passes, by colour view and depth view |
| `VulkanGpuUniformRing` | the memory of the `Frame` blocks, per frame in flight |
| `VulkanGpuFrameSets` | set 0 of a pipeline that holds more than the `Frame` block, per frame in flight |
| `VulkanRetireQueue` | when a released object is destroyed |

## Bindings

| Interface | Vulkan |
|-----------|--------|
| `ConstantsSlot::Frame` | set 0, binding 0, a **dynamic** uniform buffer (vertex and fragment) |
| frame storage | set 0, binding 1, a storage buffer of the vertex stage |
| screen texture (the slot after the numbered ones) | set 0, binding 2, a combined image sampler of the fragment stage |
| `ConstantsSlot::Draw` | the push constant range (vertex and fragment) |
| numbered texture slot n | set 1 + n, binding 0, a combined image sampler of the fragment stage |

The set 0 layout of a pipeline has the bindings its shader declares and no other (`kVulkanSetZeroFrame` and its neighbours); with none it is empty, so the texture sets keep their numbers.

A texture set layout is `VulkanTexturePipeline`'s own, so the descriptor set a `VulkanTexture` already has binds as it is, with the 2D sampler. Another sampling is another set, not another layout: the pipeline keeps a sampler per sampling and a texture a set per sampling it was drawn with, made at its first bind and gone with its image (`TakeContent()` swaps them too). No set is rewritten, since a frame in flight may hold it; a set that cannot be made leaves the draws the default one. The anisotropy limit is that of the device where it has `samplerAnisotropy`, else 1. A depth texture gets a set of the same layout from the same pools when it is made, with the nearest sampler of `VulkanGpuResources`, so `SetDepthTexture()` fills the same slots; the set is freed through the retire queue with the image. A shader declares it as a plain `Sampler2D` and reads `.r`. A shader has at most `kVulkanMaxTextureSlots` numbered slots (`kMaxNumberedTextureSlots` of a shader): each is a bound set after set 0, and a device guarantees only 4 bound sets, so a shader of more than 3 of them (the surface shaders have 5 or 6, 7 with the environment's map) needs a device with more: 7 need 8 sets. `VulkanGpuResources` reads `maxBoundDescriptorSets` of the physical device once into the pipeline context, and `VulkanGpuPipeline::Create()` refuses (with a message) a shader that does not fit (`VulkanTextureSlotsFit()`), so on such a device the 2D and the plain 3D shaders keep working and only the surface ones fail to be made. A shader that samples in the vertex stage needs another layout.

The storage block and the screen texture share set 0 because the numbered textures fill the other guaranteed ones, so one set names a uniform chunk, a block and an image: it is written the first time a frame binds that combination and not again before the frame slot comes round, which keeps the update away from sets that recorded draws use and lets no handle given out again find an old set. The image and its sampler are **copied** from the set the slot would bind (a texture's of its sampling, a depth texture's, a target's), so the three kinds need no code of their own; another texture in the screen slot rebinds set 0 alone.

## Shader table

`FindVulkanShader` (`VulkanShaderTable.cpp`) is no table: it resolves the shader in the library and returns its `VulkanSpirv` blobs and its reflected interface by value, as views into the library (valid until it is cleared or refreshed; a pipeline reads them only while it is created). A new shader is a descriptor in `config/shaders/` and a name in `ShaderIds` (`GpuTypes.h`), nothing here (the SDL GPU backend does the same: `src/Modules/SdlGpu/CLAUDE.md`). A blob that is not whole 32-bit words, or lacks a stage the interface declares, is no shader. The constant sizes are those the `.slang` declares; a pipeline description has to match them. A pipeline passes only the vertex attributes its shader reads. A shader without a fragment stage serves depth-only pipelines and no other; one with it may serve a depth-only pipeline too (an alpha test, no colour written).

## Release

A resource, a texture of the backend (`VulkanTexture`: its image and each of its sets) and a render target (`VulkanRenderTarget`) keep their Vulkan handles in a `VulkanOwnedHandles` (a `GpuOwned` of `BECore/Renderer/Gpu/`, which holds the rules of ownership) and never destroy them themselves: releasing it queues them for the frame slot of the newest frame, and `BeginFrame(slot)`, called after that slot's fence was waited on, destroys them. An object with a submit of its own (the clear of a new render target) brings that submit's fence, since a slot's fence does not cover a submit made after the slot's last one: it stays queued until the fence has signaled.

The copy into a new buffer is such a submit too. `AddCopy()` gives the queue its staging buffer, command buffer and fence, which go once the fence has signaled, at a later frame or a later copy (a load runs no frame). An object released after a copy was added outlives that copy: a buffer made and released between two frames would else be destroyed under it. `Destroy()` needs the GPU idle also when no frame ever ran.

So a caller may replace a depth texture in the middle of a run without `WaitIdle()`. A frame that began and was not submitted needs the device idle before the next `BeginFrame`, since the fence of its slot proves nothing then.

`Destroy()` (the GPU idle, the `VkDevice` and the texture set layout still alive) destroys the objects of the live resources too, which then read null handles: check them before recording a command. A resource, a texture or a target may outlive the backend.

## Render pass compatibility

Vulkan lets a pipeline draw in any pass compatible with the one it was made against: the same attachment formats and samples **and the same subpass dependencies**; load ops and layouts are free. `CreateVulkanRenderPass()` makes every pass of the backend, and its dependencies depend only on which attachments there are. So every variant of one set of attachments shares the pipelines and framebuffers: a colour format with depth, one without, and depth alone (`VulkanGpuPassKey` with no colour format). The 2D passes (swapchain, offscreen output, render target and their loading forms) are the family without depth: the 2D and ImGui pipelines draw in each of them. A pass with a dependency of its own breaks that. The dependencies cover the attachment writes before the pass (the depth writes of another frame or pass into a shared depth texture among them) and the fragment samples of the attachments, and the draws and samples of them and the copies of the colour image after it, so those need no barrier.

A depth texture starts in the undefined layout, and every pass leaves it read-only (`VulkanGpuDepthTexture::kReadLayout`): that is what a later pass samples and what a `Load` starts from. So the device turns the load of a texture no pass has written into a clear and refuses its sample. A frame that is abandoned starts a new epoch (`IsWritten()`): what it wrote counts as not happened, a first part that was submitted included.

## Frame integration

- **Life.** The backend makes the device at its start, since the 2D draws go through it, and a start that cannot make it fails. `GetGpuDevice()` gives it from then on, and null for a back buffer that is not sRGB, where only the 2D works and writes the values as they are. The backend's `Destroy()` releases the 2D painter, then destroys the device after the GPU is idle and before the texture pipeline; a caller that still holds it gets nothing from it and records nothing. A new start makes a new one, and the resources of the old one read null, so a call with one is dropped.
- **The 2D draws** record into the pass the backend has open, through `RecordInto2DPass()` (the backend's alone, by `PassKey`). It is no pass of the device: `IsRecordingPass()` stays false, so a call from outside between two batches is still refused as one outside a pass, and a draw is not counted, since the renderer counts the batch (the geometry bytes are counted by `SetFrameGeometry()` alone). The bound state lasts from one batch to the next until the backend says the pass is new, which also sets the viewport and the scissor to the whole target: it says so after every 2D pass it opens and every native recording into one.
- **A pass** is recorded into the frame's command buffer. `BeginPass` flushes the 2D batch and ends the open 2D pass (`BeginGpuTarget()`), and the first pass of a frame on the back buffer, 2D or 3D, is the one ordered after the image's earlier use: the acquire semaphore at the colour output stage, `RecordFrameBarrier()` offscreen. The backend tracks the layout the back buffer is in (undefined: nothing wrote it, and a `Load` then clears to the colour of `BeginFrame()`). A GPU pass leaves it a colour attachment, so a 2D pass must follow, at the latest the loading one `Present()` opens, which brings it to the layout it is presented or read back in.
- **Frame geometry** is a `VulkanGeometryBuffer` of the device's own: `SetFrameGeometry()` writes into the mapped memory of the frame slot, which `BeginFrame(slot)` rewinds after that slot's fence. A new chunk has a power-of-two size (`VulkanGeometryPolicy.h`), and the `BeginFrame(slot)` that follows a growth frees the chunks the last frame left unused below the largest one, so a piece that grows frame by frame does not keep every size it had, and a steady or shrinking frame makes and frees nothing. When no memory is to be had, the buffers bound before are given up, so the draw that follows is dropped.
- **Instance and storage blocks** lie in the same `VulkanGeometryBuffer` (storage ones aligned to `minStorageBufferOffsetAlignment`), whose chunks never move, so a block is a buffer and an offset of the frame slot. The device lists the blocks of the frame, which `BeginFrame(slot)` drops with the slot's memory. Adding one records nothing into the command buffer.
- **Recording** state (`_bound`) lasts one pass (for the 2D draws: until the pass is said to be new). The viewport has a negative height, so Y points up and counter-clockwise is the front; viewport and scissor are cut to the target, and either with no pixel left drops the draws. The `Frame` block goes into the ring at `SetConstants()`; the `Draw` block is pushed; set 0 (the `Frame` block, with the storage block and the screen texture) and the textures are bound at the draw, when the pipeline's layout and both blocks are known. A switch to a pipeline of the same layout (what set 0 holds, the texture slots, the `Draw` size; Vulkan counts them compatible) keeps what is bound, and a `Frame` block with the bytes of the bound one is neither written nor bound again, since the contract asks for the constants after every switch and the 2D path switches with the blend mode.
- **Dropped calls.** The device asks `GpuPassRecorder` before it records and adds the one rule that needs a Vulkan object: a resource of another device is refused. A broken call is logged once per `GpuFault`. In a skipped frame everything is dropped without a word. A pass still open at `Present()` is ended and said so; a 2D draw inside a pass is dropped by the backend.
- A framebuffer goes with either of its views: the depth texture drops its own when released, a render target does for the device that drew into it (`SetGpuDevice()`), and a rebuilt swapchain drops all of them.

## Targets

`PassDesc::target` null is the output being drawn into, so a caller that does not know about render targets (a component drawing in the editor's viewport) lands where the 2D draws around it do: the bound target between `SetRenderTarget()` and `UnsetRenderTarget()`, else the back buffer. Another target is drawn without being bound.

- A depth-only pass has no colour target, and its size is the depth texture's. The backend ends the open 2D pass for it and resumes the bound target's after it, and counts neither the back buffer nor a target as written by it: the first colour use of the back buffer is still to come.
- A target a pass has written is in the shader-read layout between passes. Every pass on it begins and ends there, so it can be sampled at any point outside its own passes, with no barrier.
- A pass of the device suspends the open 2D pass of the bound target, and `EndGpuTarget()` resumes it with a loading variant, whatever target the pass drew into.
- `Load` keeps what is there: for the bound target its `Clear()` colour and the 2D draws before the pass. A target nothing has written is cleared to `PassDesc::clearColor` (it has no frame colour, unlike the back buffer).
- The render target still bound at the backend's `Destroy()` is released by the backend; any other may outlive it ("Release").

## Colour formats

`ColorFormat::Output` is the back buffer's format, `Rgba16Float` is `kVulkanFloatColorFormat` (`ToVkColorFormat()`), which the device answers for when the format properties allow colour attachment, blending, sampling and linear filtering (`VulkanGpuResources::SupportsColorFormat()`, asked once). A pipeline's render pass is made of its `PipelineDesc::colorFormat`, so one description gives one pipeline per format and a pass on a target is compatible with the pipelines of that target's format only; the device checks it with the format of the pass target (`ValidatePipelineInPass()`).

`CreateColorTarget()` makes a `VulkanRenderTarget` of the format, never registered with ImGui. Every target (this kind and `CreateRenderTarget()`'s) has a descriptor set of the texture set layout with its own linear, clamp-to-edge sampler, in the layout every pass leaves it in, so `SetTargetTexture()` binds it like a texture, and ImGui draws a target of `CreateRenderTarget()` with the same set. `SetRenderTarget()` refuses a target that is not `Output`: the 2D pipelines are made for the back buffer's format.
