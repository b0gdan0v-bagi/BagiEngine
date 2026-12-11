# Android GLES 3.0 backend draws nothing after the system takes the GL context

- Version: 0.45.30
- Entry: android-gl-context-loss
- Date: 2026-12-10
- Bump: patch

## Added
- `WebGlRendererBackend` takes the flag `--webgl-lose-context=N`: it loses its GL context after N presented frames, as Android may, to check the recovery; `tools/mobile/android_apk.py run --lose-gl-context` runs that check on a debuggable APK, whose `BagiActivity` hands the engine the arguments of the intent extra `dev.bagi.args`. Adapt: nothing.

## Changed
- When Android gives the window back without its GL context, `WebGlRendererBackend` (the phone's renderer) puts a context of its own in place and makes its objects again instead of drawing nothing: file textures and render targets keep their objects, `RenderEvents::DeviceResetEvent` / `DeviceRestoredEvent` are sent as `SDLRendererBackend` sends them, and a texture made from pixels draws nothing from then on. Adapt: a game that keeps textures made with `IRenderer::CreateTexture()`, or its own `Renderer3D` or GPU device resources, drops them on `DeviceResetEvent` and makes them again.
- `SceneSpatialSystem` lets go of its meshes, models and `Renderer3D` on a `DeviceResetEvent` of the whole device; the next draw makes them again. Adapt: nothing.
