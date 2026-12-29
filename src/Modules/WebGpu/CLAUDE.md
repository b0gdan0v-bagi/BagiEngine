# WebGpu Module

`WebGpuModule` (`src/CoreWebGpu/`, included as `<CoreWebGpu/...>`) is the browser's renderer on **WebGPU**, the one the engine's web overlay names first (WebGL 2 is the fallback). It exists in a web build only (`ENGINE_WITH_WEBGPU`, ON there), so a desktop build and `ctest` compile none of it.

## The port

The API is `<webgpu/webgpu.h>` of **emdawnwebgpu**, the port built into the pinned emsdk (`--use-port=emdawnwebgpu`): emcc downloads it at the first web build and checks it against its hash, so nothing of it is in this repository. Its JavaScript (`library_webgpu.js`, in the Emscripten cache) is what a question about a call is answered from.

**A mapped range** of the port is a copy in the wasm heap that only `wgpuBufferUnmap` or `wgpuBufferDestroy` frees, never `wgpuBufferRelease`: a mapped buffer is unmapped or destroyed, or read with `wgpuBufferReadMappedRange`.

## The page's device

C++ cannot wait for a browser's promise, so `web/webgpu_device.js` asks for the adapter and the device before `main()` (`web/CLAUDE.md`, "`webgpu_device.js`"). A page without one is a normal page: `GetWebGpuPageDeviceReason()` (`WebGpuPageDevice.h`) says why.

## A lost device

The browser may take the device (a crashed or reset GPU). The C callback of the port does not fire for an imported device, so `webgpu_device.js` keeps the loss in the page and the backend reads it at `Initialize()`, at each frame and at a capture request. There is no recovery, as for a lost WebGL context:

- Lost before the start: `Initialize()` fails like on a page without a device, so the fallback takes the canvas.
- Lost later: the backend records nothing more, every capture pending or asked later answers an error, and in a window the page is told once (`Module.bagiGraphicsLost` of `web/shell.html`). Nothing is logged as an error.
- A test sets the page's flag and never calls `device.destroy()`: all cases share the page's device.

## Life

`WebGpuRendererBackend` is chosen by `renderer="WebGpuRendererBackend"` of a page's `ApplicationConfig.xml`; the engine's web overlay names it. It draws 2D, 3D and ImGui.

- **Fallback:** `Initialize()` needs a device, the back buffer and then the canvas, in that order. A canvas that gave a `webgpu` context gives no WebGL one, so everything that can fail on a browser without WebGPU fails before the canvas is touched, with a warning and never an error line (that fails the browser smoke), and `CreateSdlApplication` starts `fallbackRenderer="WebGlRendererBackend"`.
- **Offscreen:** `InitializeOffscreen()` makes no surface, so tests can start and destroy it repeatedly on one page.
- `Destroy()` releases the imported handle and not the page's device.

## Window

The back buffer is `RGBA8UnormSrgb` of the window's size in pixels (blending in linear light, row 0 on top), and `Present()` draws it into the canvas by a pass of its own: the canvas takes no sRGB format, so its view of one does. There is no present call: the browser shows the canvas when the frame's callback returns, so a frame is recorded and submitted within one callback. SDL creates no GL context for its window on the web, so the window's `SDL_WINDOW_OPENGL` leaves the canvas to this renderer.

## Capture

The pixels of the back buffer are copied into a buffer in the frame that takes the request and mapped by the browser frames later, so the callback comes after `Present()` (`GetMaxCaptureDelayFrames()`). `WebGpuReadback` owns the buffer and the callback and names no renderer: `Destroy()` takes the callbacks away and answers them, and a late answer of the browser finds none. A window's picture is made opaque; a target of `CreateRenderTarget()` is read at its own size with its alpha, and one of another colour format is refused (the read-back is of four bytes a pixel). `WaitIdle()` blocks only in a page linked with Asyncify; the browser cannot be waited for otherwise.

## GPU time

`WebGpuFrameTimer` gives `FrameStats::gpuMs` on a device with `timestamp-query`: the span from the begin of a frame's first render pass to the end of its last, offscreen and canvas passes included.

- **Every render pass of the frame's encoder takes its `timestampWrites`** from `NextPass()`, a new one too: which pass is last is not known when it begins, and a pass without them falls out of the span.
- **A query is not always written:** Metal may give an empty pass no timestamp, and the query keeps a zero or an older frame's time, so a time below the newest begin taken is no value.
- **No frame waits:** a ring of slots is mapped by the browser frames later, and a frame goes unmeasured while every slot waits.

## Resources

- **Release:** a resource holds its texture and view in a `WebGpuOwnedImage` (a `GpuOwned` of `BECore/Renderer/Gpu/`, which holds the rules of ownership); the backend's `WebGpuResources` releases those of the live resources at `Destroy()` (the device is the page's and outlives the backend, so nothing else would), from then on the handles are null. `IsOwnedBy()` is how a resource of another backend, or of an earlier start, is refused.
- **Destroyed in the frame that used it:** a submit that names a destroyed texture fails whole, so while the frame's encoder is open the texture of a released resource is kept until the submit. Whatever records commands elsewhere than in that encoder has to keep the same rule.
- **Checked before the API:** the device reports a bad call later, as an error of the page that fails the test run, so sizes, pixels and formats are refused by the backend first. A block texture needs sides of whole blocks (the cooker leaves any other picture RGBA8) and a format whose feature the page asked the device for (`SamplesBlockFormat()`).
- **Textures** are `RGBA8UnormSrgb` (`RGBA8Unorm` for a data texture) with the levels of `MipChain`, `RGBA16Float` with the levels as given, or the blocks of a cooked file. A texture's native handle, like a target's ImGui id, is its `WGPUTextureView`; the sampler is no part of the texture.
- **Targets** keep the contract of `../SdlGpu/CLAUDE.md`, "Targets": `SetRenderTarget()` clears at once with the colour of the last `Clear()`, else opaque black, and does nothing between frames. A float target is a `CreateColorTarget()` one: no `SetRenderTarget()` target (dropped, logged: the 2D pipelines are the back buffer's format) and no ImGui id. Every WebGPU device draws into `RGBA16Float`, so there is no format to ask about. The rules of the target, clear and capture calls are `GpuOutputState`'s (`BECore/Renderer/Gpu/`), as on the other GPU backends.
- **Files:** `WebGpuTextureLoader` serves image files while this backend is the active renderer; a file it cannot make a texture of gives a failed one, which nothing draws or counts.

## `WebGpuDevice`

The `IGpuDevice` of the backend, from its start to `Destroy()`, with the whole contract: both colour formats, sampled depth and targets, instance and storage blocks. Every rule is checked before the API and logged once per kind: those of the recording calls are `GpuPassRecorder`'s (`BECore/Renderer/Gpu/`), and the device adds what needs a WebGPU object.

- **One encoder:** passes and 2D draws go into the frame's command encoder in call order. It records one pass at a time, so `BeginPass()` flushes the 2D batch and ends the 2D pass.
- **Rings** (`WebGpuRing`): constants, frame geometry, instance blocks and storage blocks are gathered on the CPU and written by the queue just before the submit. Such a write lands before the whole submit, so every `SetConstants()`, `SetFrameGeometry()`, `AddFrameInstances()` and `AddFrameStorage()` takes a range of its own, and nothing is reused within a frame. Constants and storage blocks are bound at dynamic offsets. The first instance of `SetFrameInstances()` is the offset of the vertex buffer's binding, not of the draw, so a shader's instance index starts at 0 as on WebGL.
- **Bind groups** (`WebGpuBindings`): the layouts are made from the shader's `ShaderInterface`, never `layout: 'auto'`, so pipelines that declare the same share groups. Group 0 is `Frame` (binding 0), the read-only storage block of the vertex stage (1) and `Draw` (2), group 1 the texture of slot n (2n) and its sampler (2n + 1), as `ShaderBindings.slangh` compiles them. The samplers are kept by sampling (`TextureSampling.h`), trilinear, each made at its first use; a depth texture has a nearest one of its own. A texture group is keyed by the serial of each image, which no later image gets, with the slot's sampling, since a group holds its samplers; it is let go of when no draw asks for it for some frames. A bind group fixes how many bytes a shader sees of its storage block, so a block is bound with the next power of two of its size and the ring reserves that much: a palette that changes a little keeps its group.
- **Depth is sampled as data:** slang declares `Sampler2D` as a float texture, and `Depth32Float` binds to one only as `unfilterable-float` with a non-filtering sampler, which the layout has to say and `PipelineDesc` does not. So `WebGpuPipeline` holds its modules and makes one API pipeline per set of slots that hold a depth texture, at the first draw with that set (the set without any at creation). No shader, an app's surface shader included, declares anything for it.
- **Ownership:** a pipeline and a buffer carry the id of their device, so one of an earlier start is refused. A buffer is not destroyed with the backend: its last reference releases it. Depth textures are released as textures are ("Resources").

## 2D draws

`SubmitBatch()` hands the batch to `GpuPainter2D` over the device, inside a pass of the backend's own. The first 2D draw opens it on the output, which it loads; a back buffer nothing has drawn into in the frame starts from the frame's colour instead, and `Present()` clears one still untouched. A pass of the device, a target call and `Present()` end it. Inside a pass of the device a 2D draw is dropped and `SetRenderTarget()` does nothing; `UnsetRenderTarget()` still unbinds; each is logged once.

## ImGui

In a window the backend serves `RenderEvents::ImGui*Event` as the WebGL one does, with `ImGui_ImplSDL3` for the platform side and a renderer of its own (`WebGpuImGuiRenderer`), since no ImGui backend is vendored for WebGPU. It records into the back buffer's pass with the pipeline of `ImGui.slang`, its own rings and bind groups. What it does alike with the WebGL one is in `../SDL/CLAUDE.md`, "ImGui + SDL3".

- **Textures:** ImGui asks for them as it goes; they are `RGBA8Unorm`, whose texels are taken as they are. What `ImGui::Image` shows is the `WGPUTextureView` of an engine texture or target.
- **A released texture** still named by a draw list: a submit that names a destroyed texture fails whole, so a command draws only a view that a live image of `WebGpuResources` has (compared by address, never dereferenced), else nothing.
- `Destroy()` stops the renderer and the platform backend first, when nothing else has.

## Tests

`BagiWebGpuTests` (`.claude/rules/tests-module.md`, "GPU tests"): a browser runs it. Only the full run builds and runs the page (ctest `BagiWebGpuPageTests`); the everyday `ctest` compiles none of it. The page has no shader tool: a case takes its shader as WGSL text from `CookedShader()` (`tests/WebGpu/WebGpuCookedShaders.cpp`), and a shared case that needs the tool itself is skipped by `CompilesShaders()`. A file of the source tree is preloaded by `tests/WebGpu/CMakeLists.txt`.
