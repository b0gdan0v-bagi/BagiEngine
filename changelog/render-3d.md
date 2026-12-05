# 3D shadows of a directional light, and an SDL3 GPU device next to Vulkan

- Version: 0.37.5
- Entry: render-3d
- Date: 2026-12-05
- Bump: patch

## Added
- `Renderer3D` casts the shadow of a directional light: `DirectionalLight::shadow` (`DirectionalShadow`: the covered sphere, the map resolution, the bias) adds a depth-only pass before the lit one. `IGpuDevice` gained the depth-only pass and `SetDepthTexture()`, so a later pass samples a depth texture; the constants limit is per slot (`MaxConstantsBytes()`). Adapt: nothing; a game's 3D scene sets `shadow` on its light to get one.
- `SdlGpuModule` (`ENGINE_WITH_SDL_GPU`, on wherever Vulkan is; off on web and Android): `IGpuDevice` on SDL3 GPU (Metal on macOS, Vulkan elsewhere), without a window for now; the same cube and shadow pixel cases pass on it and on Vulkan. Adapt: nothing; a game that turns `ENGINE_WITH_VULKAN` off gets it off too unless it sets `ENGINE_WITH_SDL_GPU`.
- `cmake/BagiShaders.cmake`: the Slang build step shared by the GPU backends. Adapt: nothing.

## Changed
- The stress cube scene shows the cube's shadow on a floor. Adapt: nothing.
