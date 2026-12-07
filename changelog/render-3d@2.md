# The SDL GPU backend in a window: 2D, textures, ImGui and the editor

- Version: 0.40.1
- Entry: render-3d
- Merge: 2
- Date: 2026-12-07
- Bump: patch

## Added
- `RenderBackendChoice::SdlGpuApi` (`--backend=sdl-gpu-api`, or the backend of the config): the engine's own renderer on the SDL3 GPU API in a window (Metal on macOS, Vulkan elsewhere), with 2D on the shared path, textures from files, ImGui and the editor, its floating windows included. `Auto` does not pick it. Adapt: nothing; a game tries it with `--backend=sdl-gpu-api`.
- ImGui's SDL GPU backend (`imgui_impl_sdlgpu3`, three upstream files unedited, the imgui row of `THIRD_PARTY_NOTICES.md`), compiled when `ENGINE_WITH_SDL_GPU` is on. Adapt: nothing.

## Changed
- The perf, stress and control tools know the backend `sdl-gpu-api`; on it `gpuMs` has no value, since the SDL GPU API has no timestamp queries. Adapt: nothing.
