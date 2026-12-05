# SdlGpu Module

`SdlGpuModule` (`src/CoreSdlGpu/`, included as `<CoreSdlGpu/...>`) is a renderer backend on the **SDL3 GPU API**, one level below `SDL_Renderer`: `--backend=sdl-gpu` is something else, `SDLRendererBackend` on SDL's GPU driver. Built with `ENGINE_WITH_SDL_GPU`; links `BECoreModule`, `EventsModule` and `SDLModule`. SDL types are forward declared in headers. The rules shared with the other backends: `.claude/rules/rendering-module.md`.

## `SdlGpuRendererBackend`

An `IRenderer` that draws without a window, for `BagiSdlGpuTests`: no `BE_CLASS`, so neither the factory, a config nor `--backend` can choose it, `Initialize(window)` refuses, no game links it, and there is no swapchain, no ImGui and no 2D (the 2D draws are dropped and logged once). It makes no textures and no render targets.

## Shaders

`SdlGpuShaderTable` gives a `ShaderId` in the form of a driver (Metal source on Apple only, SPIR-V everywhere) with the resource counts SDL is told of; what the shader declares is `Render3D/ShaderInterface`, how it is compiled and bound `.claude/rules/rendering-module.md`, "Generic GPU interface and 3D".

- SDL reads none of those counts back from the code: a wrong count shows only when a pipeline is made or a draw reads the resource.
- SDL numbers uniform slots from 0 per stage, as `ConstantsSlot`; both stages of a shader with a `Draw` block are told of two slots, whether they read both or not.
- A shader without a fragment stage gets the module's empty one (`shaders/EmptyFragment.slang`).
- A new shader: its `compile_sdl_shader` lines (`CMakeLists.txt`) and its rows in `SdlGpuShaderTable.cpp`, beside the shared ones (`../Vulkan/src/CoreVulkan/Gpu/CLAUDE.md`, "Shader table").

## Life

- `InitializeOffscreen(width, height, driver)` (`SdlGpuDriver`: `Metal`, `Vulkan`) tells `SdlGpuError::NoDriver`, a fact about the machine (the video system cannot start, or SDL offers no device of that driver), from `Failed`. A failed start leaves nothing behind.
- The device is made in SDL's **debug mode**.
- `Destroy()` releases every SDL object the backend made, cancels an open frame, answers a pending capture with an error and gives back its reference on the video subsystem; the backend can start again.
- **Frames:** `BeginFrame()` waits for the fence of the frame slot (`kMaxFramesInFlight`) and takes a command buffer; `Present()` submits it with a fence. `EndFrame()` submits nothing. A frame that nothing wrote into the back buffer is cleared at `Present()`.
- **Capture:** the copy of the back buffer goes into the same command buffer; `Present()` waits for its fence and calls back (a stall).
- **Colour:** the back buffer is `R8G8B8A8_UNORM_SRGB` (red first, so the read-back needs no swizzle), and the clear colour is handed to SDL linear.

## Video and drivers

- A device needs the SDL video subsystem on a video driver that can serve it. The backend takes a reference on it, and starts it when nothing has: on Apple with `SDL_HINT_MAC_BACKGROUND_APP` (no Dock icon, no focus taken), elsewhere on the video driver `offscreen` (not tried on Linux or Windows). The hints are put back afterwards. A process whose video subsystem is already on `dummy` (a `--headless` game) gets `NoDriver`.
- Metal needs the `cocoa` video driver, so a logged-in macOS session.
- SDL's Vulkan driver loads the loader itself and does not find the vendored one next to an executable on macOS: whoever wants it names it in `SDL_HINT_VULKAN_LIBRARY` (`tests/SdlGpu/SdlGpuTestSupport.h`).

## SDL asserts instead of answering

A call that breaks a rule of the SDL GPU API is an `SDL_assert_release` in debug mode, not an error return: a dialog, or the end of the process with `SDL_ASSERT=abort`. So the backend checks **before** it calls SDL (a stopped backend, a frame that is not open), and a new call into SDL gets its check in this module.
