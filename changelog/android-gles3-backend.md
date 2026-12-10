# Android draws no 3D: the phone's SDL renderer has no GPU device; run the WebGL 2 backend on GLES 3.0 there

- Version: 0.45.29
- Entry: android-gles3-backend
- Date: 2026-12-10
- Bump: patch

## Added
- `ApplicationConfig` has `fallbackRenderer`: the renderer backend created when the configured one fails to initialise (never in a headless run or with `--backend=`). Adapt: nothing; a game that wants a fallback names it in its `ApplicationConfig.xml`.

## Changed
- The Android build compiles `WebGlModule` (`ENGINE_WITH_WEBGL` is forced on there, linked with `GLESv3`), and the engine's `mobile/config` runs `WebGlRendererBackend` on GLES 3.0 with `SDLRendererBackend` as the fallback, so 3D scenes draw on the phone; the window gets `SDL_WINDOW_OPENGL`. Adapt: a game whose own `mobile/config/ApplicationConfig.xml` sets `renderer="SDLRendererBackend"` draws no 3D until it sets `renderer="WebGlRendererBackend" fallbackRenderer="SDLRendererBackend"` and adds `SDL_WINDOW_OPENGL` to its `SDLWindowConfig.xml`.
- `WebGlRendererBackend` stops drawing (an error in the log) when the system replaces the GL context (`SDL_EVENT_RENDER_DEVICE_RESET`); rebuilding its objects is the entry `android-gl-context-loss`. Adapt: nothing.
