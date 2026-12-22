# WebGpu Module

`WebGpuModule` (`src/CoreWebGpu/`, included as `<CoreWebGpu/...>`) is the browser's second renderer, on **WebGPU**. It exists in a web build only (`ENGINE_WITH_WEBGPU`, ON there), so a desktop build and `ctest` compile none of it.

## The port

The API is `<webgpu/webgpu.h>` of **emdawnwebgpu**, the port built into the pinned emsdk (`--use-port=emdawnwebgpu`): emcc downloads it at the first web build and checks it against its hash, so nothing of it is in this repository. Its JavaScript (`library_webgpu.js`, in the Emscripten cache) is what a question about a call is answered from.

## The page's device

C++ cannot wait for a browser's promise, so `web/webgpu_device.js` asks for the adapter and the device before `main()` (`web/CLAUDE.md`, "`webgpu_device.js`"). A page without one is a normal page: `GetWebGpuPageDeviceReason()` (`WebGpuPageDevice.h`) says why.

## Life

`WebGpuRendererBackend` is chosen by `renderer="WebGpuRendererBackend"` of a page's `ApplicationConfig.xml`; no shipped config names it. It clears, presents and makes textures and render targets: no draw and no ImGui.

- **Fallback:** `Initialize()` needs a device, the back buffer and then the canvas, in that order. A canvas that gave a `webgpu` context gives no WebGL one, so everything that can fail on a browser without WebGPU fails before the canvas is touched, with a warning and never an error line (that fails the browser smoke), and `SDL3ApplicationFabric` starts `fallbackRenderer="WebGlRendererBackend"`.
- **Offscreen:** `InitializeOffscreen()` makes no surface, so tests can start and destroy it repeatedly on one page.
- `Destroy()` releases the imported handle and not the page's device.

## Window

The back buffer is `RGBA8UnormSrgb` of the window's size in pixels (blending in linear light, row 0 on top), and `Present()` draws it into the canvas by a pass of its own: the canvas takes no sRGB format, so its view of one does. There is no present call: the browser shows the canvas when the frame's callback returns, so a frame is recorded and submitted within one callback. SDL creates no GL context for its window on the web, so the window's `SDL_WINDOW_OPENGL` leaves the canvas to this renderer.

## Capture

The pixels of the back buffer are copied into a buffer in the frame that takes the request and mapped by the browser frames later, so the callback comes after `Present()` (`GetMaxCaptureDelayFrames()`). `WebGpuReadback` owns the buffer and the callback and names no renderer: `Destroy()` takes the callbacks away and answers them, and a late answer of the browser finds none. A window's picture is made opaque; a target of `CreateRenderTarget()` is read at its own size with its alpha, and one of another colour format is refused (the read-back is of four bytes a pixel). `WaitIdle()` blocks only in a page linked with Asyncify; the browser cannot be waited for otherwise.

## Resources

- **Release:** a resource holds its texture and view in a `WebGpuOwnedImage`; the backend's `WebGpuResources` releases those of the live resources at `Destroy()` (the device is the page's and outlives the backend, so nothing else would), from then on the handles are null. `IsOwnedBy()` is how a resource of another backend, or of an earlier start, is refused.
- **Destroyed in the frame that used it:** a submit that names a destroyed texture fails whole, so while the frame's encoder is open the texture of a released resource is kept until the submit. Whatever records commands elsewhere than in that encoder has to keep the same rule.
- **Checked before the API:** the device reports a bad call later, as an error of the page that fails the test run, so sizes, pixels and formats are refused by the backend first. A block texture needs sides of whole blocks (the cooker leaves any other picture RGBA8) and a format whose feature the page asked the device for (`SamplesBlockFormat()`).
- **Textures** are `RGBA8UnormSrgb` (`RGBA8Unorm` for a data texture) with the levels of `MipChain`, `RGBA16Float` with the levels as given, or the blocks of a cooked file. A texture's native handle, like a target's ImGui id, is its `WGPUTextureView`; the sampler is no part of the texture.
- **Targets** keep the contract of `../SdlGpu/CLAUDE.md`, "Targets": `SetRenderTarget()` clears at once with the colour of the last `Clear()`, else opaque black, and does nothing between frames. A float target is a `CreateColorTarget()` one: no `SetRenderTarget()` target (dropped, logged: the 2D pipelines are the back buffer's format) and no ImGui id. Every WebGPU device draws into `RGBA16Float`, so there is no format to ask about.
- **Files:** `WebGpuTextureLoader` serves image files while this backend is the active renderer; a file it cannot make a texture of gives a failed one, which nothing draws or counts.

## Tests

`BagiWebGpuTests` (`.claude/rules/tests-module.md`, "GPU tests"): a browser runs it, no ctest preset does.
