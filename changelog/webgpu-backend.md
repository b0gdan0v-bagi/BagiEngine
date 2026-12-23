# Web: a page draws with WebGPU and falls back to WebGL 2

- Version: 1.6.0
- Entry: webgpu-backend
- Date: 2026-12-23
- Bump: minor

## Added
- `WebGpuRendererBackend` (`src/Modules/WebGpu/`): a web page draws 2D, lit 3D, shadows, post effects and ImGui with WebGPU, from the same Slang shaders, which the cook now also writes as WGSL.
- The CMake option `ENGINE_WITH_WEBGPU` (web only, ON by default). The binding is emcc's port `emdawnwebgpu`, downloaded at the first web build.
- `?webgpu=0` in the address of a page draws it with WebGL 2; `?frame-report=N` measures N frames, and `tools/web/web_frames.py` reads the report.
- GPU frame time in the browser, on WebGPU and on WebGL 2.
- `IRenderer::GetMaxCaptureDelayFrames()`: how many frames after its present a capture may still answer (0 by default).

## Changed
- The engine's page config names WebGPU as `renderer` and WebGL 2 as `fallbackRenderer`. Adapt: an app with its own `web/config/ApplicationConfig.xml` stays on the renderer it names; name both renderers there to follow.
- Every cook also makes the WGSL form of each shader. Adapt: cook the shaders again; an app shader that does not translate to WGSL now fails its cook and has to be fixed.
- `fallbackRenderer` is also taken when `renderer` names a backend that is not in the build, on every platform.
