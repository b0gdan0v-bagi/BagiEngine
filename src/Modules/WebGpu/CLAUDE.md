# WebGpu Module

`WebGpuModule` (`src/CoreWebGpu/`, included as `<CoreWebGpu/...>`) is the browser's second renderer, on **WebGPU**. It exists in a web build only (`ENGINE_WITH_WEBGPU`, ON there), so a desktop build and `ctest` compile none of it.

## The port

The API is `<webgpu/webgpu.h>` of **emdawnwebgpu**, the port built into the pinned emsdk (`--use-port=emdawnwebgpu`): emcc downloads it at the first web build and checks it against its hash, so nothing of it is in this repository. Its JavaScript (`library_webgpu.js`, in the Emscripten cache) is what a question about a call is answered from.

## The page's device

C++ cannot wait for a browser's promise, so `web/webgpu_device.js` asks for the adapter and the device before `main()` (`web/CLAUDE.md`, "`webgpu_device.js`"). A page without one is a normal page: `GetWebGpuPageDeviceReason()` (`WebGpuPageDevice.h`) says why.
