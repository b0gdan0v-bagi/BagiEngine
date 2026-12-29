# SdlGpu Module

`SdlGpuModule` (`src/CoreSdlGpu/`, included as `<CoreSdlGpu/...>`) is a renderer backend on the **SDL3 GPU API**, one level below `SDL_Renderer`: `--backend=sdl-gpu` is something else, `SDLRendererBackend` on SDL's GPU driver. Built with `ENGINE_WITH_SDL_GPU`; links `BECoreModule`, `EventsModule` and `SDLModule`. SDL types are forward declared in headers. The rules shared with the other backends: `.claude/rules/rendering-module.md`.

## `SdlGpuRendererBackend`

An `IRenderer` chosen by `renderer="SdlGpuRendererBackend"` or `--backend=sdl-gpu-api`; every app executable links the module whole. It draws 2D and makes textures, render targets and an `IGpuDevice`, in a window ("Window", with "ImGui") or without one (`BagiSdlGpuTests`).

## 2D draws

The start turns the `IRenderer` batcher on. `SubmitBatch()` is the only 2D draw: the backend's `GpuPainter2D` records it through the backend's `IGpuDevice` into a render pass that the backend owns, with the clip as the scissor.

- **The 2D pass** is opened by the first draw that needs it (`PrepareDraw()`, which refuses a draw without a frame, inside a pass of the device and under a clip that leaves no pixel) and stays open over batches. It loads what the output has; a back buffer nothing wrote this frame is cleared to the frame colour.
- **Everything else ends it**, since SDL begins no pass while another is open: `BeginPass()` of the device (after a `Flush()`), the target calls, `Present()` and `Destroy()` (before the command buffer is cancelled). Whatever new records into the frame's command buffer ends it first.
- **The way in** is `RecordInto2DPass()` of the device (the backend's alone, by `PassKey`). It is no pass of the device: a call from outside between two batches is still refused as one outside a pass, and a draw is not counted, since the renderer counts the batch. What is bound lasts until the backend says the pass is another one.
- A texture of another backend, or of an earlier start, is refused by `CanDrawTexture()`, so it is not counted. `Destroy()` releases the painter before the device.

## Resources

- **Release:** SDL defers every `SDL_ReleaseGPU*` until the GPU is done with the object, so there is no retire queue, and nothing is cycled. The rules of ownership are `GpuOwned.h`'s (`BECore/Renderer/Gpu/`), the module gives the release. A resource (textures included) keeps its SDL handle in a `SdlGpuOwnedHandles` member; the `SdlGpuObjects` of the backend releases those of the live resources at `Destroy()`, from then on they read null. `IsOwnedBy()` is how a resource of another backend, or of an earlier start, is refused before SDL sees it.
- **Uploads** go through a command buffer of their own, submitted at once (`UploadToSdlGpu()`), so what is made in the middle of a frame, or of a pass, is filled before the frame's buffer runs.
- **Textures** are `R8G8B8A8_UNORM_SRGB` (`R8G8B8A8_UNORM` for a data texture) with the levels of `MipChain`, sampled trilinear, as on Vulkan, and as the binding's sampling says. With SDL's Vulkan driver an uncompressed one is a colour target too, against wrong mip levels on Intel (`SampledTextureUsage()`).
- **Half-float textures:** `CreateHdrTexture()` makes an `R16G16B16A16_FLOAT` texture of the levels as given (`SdlGpuTexture`, the same sampler), refusing, logged, where `SDL_GPUTextureSupportsFormat()` says no, since SDL asserts.
- **Block textures:** `GetSampledBlockFormat()` is ASTC 4x4, else BC7 (SDL has no ETC2), as `SDL_GPUTextureSupportsFormat` says; SDL 3.2.0's Vulkan driver enables no compression feature, and needs none for a format it reports. The loader hands it to the load job, and a cooked file is uploaded as blocks. Their transfer rows are given as 0: SDL's Vulkan driver takes no row shorter than a block.
- **Files:** `SdlGpuTextureLoader` serves image files while this backend is the active renderer. A file it cannot make a texture of gives a failed one without an SDL texture, which `IsOwnedBy()` refuses, so nothing draws or counts it.
- **What Metal would end the process for** is refused or avoided: a vertex stride or attribute offset that is no multiple of 4 (refused for every backend by `ValidatePipelineDesc()`), a buffer copy of another size (the buffer is made larger than asked), a texture past `kSdlGpuMaxTextureSide`, a vertex or instance buffer that no input of the shader reads (the pipeline declares only the ones it reads).

## `SdlGpuDevice`

The backend makes it at its start, since the 2D draws go through it, and a start that cannot make it fails; `Destroy()` takes it, and a caller that still holds it gets nothing from it. Its contract is that of `IGpuDevice`, whose rules it shares with the other devices: one about a description goes into `GpuValidation`, one about a recording call into `GpuPassRecorder`.

- Passes are recorded into the frame's command buffer; without one (no `BeginFrame()`) they are skipped silently. A load of a back buffer nothing wrote this frame clears to the frame colour, and one of a depth texture nothing wrote clears too.
- A depth-only pass opens no colour target, has the size of its depth texture and counts no colour image as written, so a frame of such passes alone is still cleared to the frame colour at `Present()`.
- **Sampling:** the device keeps a sampler per sampling, made at its first use. SDL tells no anisotropy limit and needs none asked: its Vulkan driver takes only a device that has the feature, so the limit is `kMaxTextureAnisotropy` on both drivers.
- A depth texture is sampled in the fragment slots of the textures, through a sampler of the device that is nearest and compares nothing. SDL orders the writes of a pass before the samples of a later one by itself.
- **SDL keeps what the contract does not:** pushed uniforms survive a pipeline change, so which blocks are set is the recorder's to know. A block goes to the vertex and the fragment uniform slot of its `ConstantsSlot` number. Textures are bound at the draw, since a pipeline change loses them on Metal.
- **Frame geometry** (`SdlGpuFrameGeometry`): SDL records no copy inside a render pass, so the copies of a frame go into one command buffer of their own, which `Present()` submits before the frame's, in one copy pass: a pass per set is a blit encoder per 2D batch on Metal. The first set of a frame cycles the vertex, index and transfer buffers and the later ones are written beside it without cycling, since SDL would keep a whole buffer for each cycled set. A copy per set is much of the cost of a 2D batch, so only the first is recorded at once, since a draw binds the buffer as the cycle left it; the later ones are recorded together, per buffer, by `Present()` and before their buffer is outgrown. A full buffer is replaced by one that holds the whole frame.
- **Instance blocks** go the same way, into a stream of their own. A set is bound as soon as it is added, a block at any later time of its frame, so an outgrown instance buffer is released only at the next `BeginFrame()`.
- **Storage blocks:** SDL binds a storage buffer from its start, so each block of a frame is a buffer of its own, filled in the same copy pass, kept for the later frames and cycled. It is bound at the draw, and **again after a pipeline change**: SDL's Metal driver puts it behind the uniform slots of the bound pipeline and does not rebind it by itself, so the second block of another pipeline takes its place.
- **The vendored SDL (3.2.0) and instancing:** its Metal driver binds the wrong buffer in an `SDL_BindGPUVertexBuffers()` call that starts past slot 0, so the instances are bound at the draw, in one call with the vertices, and the device holds the caller's vertex and instance buffers while they are bound. It takes `instance_step_rate` as the divisor, so the pipeline says 1; a later SDL reserves the field and asks for 0.
- Y of SDL's viewport needs no flip. A viewport or scissor with no pixel left is not handed to SDL: the recorder drops the draws.

## Targets

`SdlGpuRenderTarget` is a colour attachment for passes and 2D draws that `ImGui::Image` samples: its ImGui id is the `SDL_GPUTexture*`, as that of a texture is its native handle.

- A new target is cleared to opaque black in a command buffer of its own, since a floating ImGui window samples it also when no frame draws (a minimized main window). `IsWritten()` stays false until the engine writes it.
- `SetRenderTarget()` clears the target at once, in a pass of its own, with the colour of the last `Clear()`, else opaque black; `Clear()` never fills the back buffer, as on Vulkan. Between frames and inside a pass of the device it binds nothing, since SDL opens no pass inside a pass. The rules of the target, clear and capture calls are `GpuOutputState`'s (`BECore/Renderer/Gpu/`), as on Vulkan.
- A `Load` of a target nothing has written clears it to `PassDesc::clearColor`: it has no frame colour.
- **Colour formats:** `ColorFormat::Rgba16Float` is `kSdlGpuFloatColorFormat` (`ToSdlGpuColorFormat()`); `SupportsColorFormat()` asks `SDL_GPUTextureSupportsFormat()` for colour target and sampler, and `CreatePipeline()` and `CreateColorTarget()` refuse a format it denies, since SDL asserts. A pipeline's colour format comes from its `PipelineDesc`, and `SetPipeline()` refuses one that is not the open pass's target's. `SetTargetTexture()` samples a written target of another pass with the texture sampler (one level, so linear and clamped). A float target is no `SetRenderTarget()` target (the 2D pipelines are the back buffer's format), has no capture (the read-back is four bytes a pixel) and no ImGui id.
- A target still bound at `Present()` is unbound and said so. One may be released at any time, and held past `Destroy()`, unlike a Vulkan target.

## Shaders

`SdlGpuShaderTable` answers from the `ShaderLibrary` (`BECore/Renderer/Shader/CLAUDE.md`; there is no shader step in this module's `CMakeLists.txt`): a `ShaderId` in the form of a driver (`Metal` blobs, entries `vsMain` / `fsMain`, or `SdlSpirv`, entry `main`) with the resource counts SDL is told of, which it derives from the reflected interface; what the shader declares is `Render3D/ShaderInterface`, how it is compiled and bound `.claude/rules/rendering-module.md`, "Generic GPU interface and 3D".

- SDL reads none of those counts back from the code: a wrong count shows only when a pipeline is made or a draw reads the resource.
- SDL numbers uniform slots from 0 per stage, as `ConstantsSlot`; both stages of a shader with a `Draw` block are told of two slots, whether they read both or not.
- A storage buffer of the SPIR-V 1.0 form is a `BufferBlock` of the `Uniform` class, as `slangc` writes a `StructuredBuffer`: the `StorageBuffer` class would need an extension SDL's Vulkan instance does not enable.
- A shader without a fragment stage gets the fragment blob of the content shader `EmptyFragment` (`config/shaders/`; its `vsMain` is a stand-in, since a descriptor needs a vertex entry), and ImGui's pipeline takes the blobs of `ImGui` through `FindSdlGpuStage`; both are named in `BackendShaderIds` (`BECore/Renderer/Shader/`), not `ShaderIds`.
- A new shader is a descriptor in `config/shaders/` (`Renderer/Shader/CLAUDE.md`), nothing here. A blob lives in the library until it is refreshed, so `SdlGpuShader` is used while the pipeline is made, not kept.

## Life

- `InitializeOffscreen(width, height, driver)` (`SdlGpuDriver`: `Metal`, `Vulkan`) tells `SdlGpuError::NoDriver`, a fact about the machine (the video system cannot start, or SDL offers no device of that driver), from `Failed`. A failed start leaves nothing behind.
- The offscreen device is in SDL's **debug mode** unless `InitializeOffscreen()` is told otherwise, a window's only without `NDEBUG`.
- `Destroy()` releases every SDL object the backend made, cancels an open frame, answers a pending capture with an error and gives back its reference on the video subsystem; the backend can start again.
- **Frames:** `BeginFrame()` waits for the fence of the frame slot (`kMaxFramesInFlight`) and takes a command buffer; `Present()` submits it with a fence (a first part may have gone before it: "ImGui"). `EndFrame()` submits nothing. A frame that nothing wrote into the back buffer is cleared at `Present()`. A failure of a call a frame makes every time is logged through `SdlGpuFailureStreak`, never by a bare `LOG_ERROR`.
- **Capture:** the copy of the back buffer, or of the target of `RequestTargetCapture()`, goes into the same command buffer, into a download buffer made for it (a target may be larger than the back buffer); `Present()` waits for its fence and calls back (a stall). A target nothing has written is an error, and the ImGui shutdown answers a pending capture of a target with one.
- **Colour:** the back buffer is `R8G8B8A8_UNORM_SRGB` (red first, so the read-back needs no swizzle), and the clear colour is handed to SDL linear.

## Allocations

A steady frame reads 0 allocations (`FrameStats::allocCount`). What Metal, or a Vulkan driver over it, allocates with `operator new` below a call is under `MemTag::Driver`, held around these calls alone: the acquire of a command buffer, the upload of the frame geometry, the begin of a render pass, the blit into the swapchain and the submits. A new SDL call that allocates below gets the tag there.

- **SDL's own `SDL_malloc`** is counted with the call it runs in: under `FrameStats::allocCount` in a call without the tag (map of a transfer buffer, binds, uniform pushes, draws), under `MemTag::Driver` (`driverAllocCount`) inside a tagged one. SDL 3.2.0 grows its pools (tracking arrays, descriptor caches, cycled buffers) when the GPU falls behind, not at every frame, so a rise of `driverAllocCount` may be those. A tag hides such a block, so before tagging a call see that SDL does not allocate in it at every frame.
- **Counting by test** needs a device without debug mode, in a process where none was made in it: the validation layers allocate inside calls that otherwise do not (`tests/SdlGpu/SdlGpuFrameAllocTest.cpp`).
- Measured on macOS only; the ImGui frame of the editor is not.

## Window

`Initialize(window)` takes an `SDLMainWindow` that is not headless. It drives its frames as the offscreen backend does, except that the application's events call `Present()` and `Destroy()`; `Destroy()` gives the window back, which must still live.

- **Driver:** Metal on Apple, SDL's Vulkan elsewhere (the build has no DXIL, so no D3D12). The window flags follow it (`SDLUtils::ApplyStartOptions`); a config that names `SdlGpuRendererBackend`, with no `--backend`, gets the SDL GPU API's flags from the fabric (`SDLUtils::WindowBackendFor`), so no `SDL_WINDOW_VULKAN` on Apple.
- **One back buffer:** the frame is never drawn into the swapchain image; `Present()` copies the back buffer into it. So the 2D pipelines have one colour format, and capture and the pixel tests are the same with and without a window. The swapchain is `SDR_LINEAR` (sRGB, the copy changes no value); a window without it fails the start.
- **Present mode** (`SdlGpuSwapchainPolicy.h`) is chosen as Vulkan's.
- **Resize:** `BeginFrame()` gives the back buffer the window's pixel size. A minimized or zero-sized window records nothing, keeps a pending capture and sleeps.
- **The swapchain image** is acquired in `Present()`, last: SDL cancels no command buffer that holds one. The wait for it and for the slot's fence is `FrameStage::Wait`. No image (a window that shows nothing) just submits.
- A window's capture of its back buffer is opaque; a render target keeps its alpha.
- The SDL GPU API has no timestamp queries, so `FrameStats::gpuMs` has no value.
- No gtest drives a window: `BagiStressControlSmoke.sdl-gpu-api` draws in a hidden one.

## ImGui

The `RenderEvents::ImGui*Event` are served in a window alone, with the upstream `imgui_impl_sdlgpu3` (`src/Modules/imgui/`, unedited; `SdlGpuRendererBackendImGui.cpp`). ImGui goes into the back buffer, in a pass after the upload of its draw data, which SDL records outside any pass.

- **Colour:** ImGui means sRGB values and every target here encodes on write, so it is drawn with a pipeline of the engine (`config/shaders/ImGui.slang`, the upstream shaders with the vertex colour made linear): one for the back buffer, one for the swapchain format of the windows outside the main one.
- **Those windows** are drawn by a handler of the backend that replaces the upstream `Renderer_RenderWindow`, which knows only the upstream pipeline. It submits before `Present()` does, so when such a window exists and the frame recorded a pass on a target, `OnImGuiRender()` submits the frame geometry and the command buffer so far and records on in a new one, as on Vulkan. No swapchain image is held then, so every such frame is split.
- `Destroy()` stops ImGui's backends first, when nothing else has.

## Video and drivers

- A device needs the SDL video subsystem on a video driver that can serve it. The backend takes a reference on it, and starts it when nothing has: on Apple with `SDL_HINT_MAC_BACKGROUND_APP` (no Dock icon, no focus taken), elsewhere on the video driver `offscreen` (not tried on Linux or Windows), and everywhere with the display free to sleep. The hints are put back afterwards. A process whose video subsystem is already on `dummy` (a `--headless` app) gets `NoDriver`.
- Metal needs the `cocoa` video driver, so a logged-in macOS session.
- SDL's Vulkan driver loads the loader itself and does not find the vendored one next to an executable on macOS: whoever wants it names it in `SDL_HINT_VULKAN_LIBRARY` (`tests/SdlGpu/SdlGpuTestSupport.h`).

## Checking by hand

`BagiStressControlSmoke.sdl-gpu-api` sees no window on the screen. After a change of the window or of ImGui, run `BagiStress` or `BagiDemo` with `--backend=sdl-gpu-api`:

- The window cases and the editor of `../Vulkan/CLAUDE.md`, "Checking by hand": resize and minimize, a high-density display, a docked panel and a floating window of the same colour, the viewport as bright as the app, Ctrl+Shift+E there and back.
- Against Vulkan: `tools/control/bagi_backends.py <exe> <scenario> --out <folder> --backends vulkan,sdl-gpu-api` (`tools/control/CLAUDE.md`).

## SDL asserts instead of answering

A call that breaks a rule of the SDL GPU API is an `SDL_assert_release` in debug mode, not an error return: a dialog, or the end of the process with `SDL_ASSERT=abort`. So the backend and its device check **before** they call SDL, and a new call into SDL gets its check in this module.
