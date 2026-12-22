# WebGpu Module

`WebGpuModule` (`src/CoreWebGpu/`, included as `<CoreWebGpu/...>`) is the browser's second renderer, on **WebGPU**. It exists in a web build only (`ENGINE_WITH_WEBGPU`, ON there), so a desktop build and `ctest` compile none of it.

## The port

The API is `<webgpu/webgpu.h>` of **emdawnwebgpu**, the port built into the pinned emsdk (`--use-port=emdawnwebgpu`): emcc downloads it at the first web build and checks it against its hash, so nothing of it is in this repository. Its JavaScript (`library_webgpu.js`, in the Emscripten cache) is what a question about a call is answered from.

## The page's device

C++ cannot wait for a browser's promise, so `web/webgpu_device.js` asks for the adapter and the device before `main()` (`web/CLAUDE.md`, "`webgpu_device.js`"). A page without one is a normal page: `GetWebGpuPageDeviceReason()` (`WebGpuPageDevice.h`) says why.

## Life

`WebGpuRendererBackend` is chosen by `renderer="WebGpuRendererBackend"` of a page's `ApplicationConfig.xml`; no shipped config names it. It clears and presents: no texture, no render target, no draw and no ImGui.

- **Fallback:** `Initialize()` needs a device, the back buffer and then the canvas, in that order. A canvas that gave a `webgpu` context gives no WebGL one, so everything that can fail on a browser without WebGPU fails before the canvas is touched, with a warning and never an error line (that fails the browser smoke), and `SDL3ApplicationFabric` starts `fallbackRenderer="WebGlRendererBackend"`.
- **Offscreen:** `InitializeOffscreen()` makes no surface, so tests can start and destroy it repeatedly on one page.
- `Destroy()` releases the imported handle and not the page's device.

## Window

The back buffer is `RGBA8UnormSrgb` of the window's size in pixels (blending in linear light, row 0 on top), and `Present()` draws it into the canvas by a pass of its own: the canvas takes no sRGB format, so its view of one does. There is no present call: the browser shows the canvas when the frame's callback returns, so a frame is recorded and submitted within one callback. SDL creates no GL context for its window on the web, so the window's `SDL_WINDOW_OPENGL` leaves the canvas to this renderer.

## Capture

The pixels of the back buffer are copied into a buffer in the frame that takes the request and mapped by the browser frames later, so the callback comes after `Present()` (`GetMaxCaptureDelayFrames()`). `WebGpuReadback` owns the buffer and the callback and names no renderer: `Destroy()` takes the callbacks away and answers them, and a late answer of the browser finds none. A window's picture is made opaque. `WaitIdle()` blocks only in a page linked with Asyncify; the browser cannot be waited for otherwise.

## Tests

`BagiWebGpuTests` (`.claude/rules/tests-module.md`, "GPU tests"): a browser runs it, no ctest preset does.
