# Vulkan Module Guidelines

## Overview

`VulkanModule` is a renderer backend: `VulkanRendererBackend` implements `IRenderer` (see `.claude/rules/rendering-module.md` for the rules shared with the others; `SdlGpuModule` is the other backend with an `IGpuDevice`). It is selected by `renderer="VulkanRendererBackend"` in `config/ApplicationConfig.xml`; the window itself still comes from `SDLMainWindow` (`SDL_WINDOW_VULKAN` in `config/SDLWindowConfig.xml`). Links `BECoreModule`, `EventsModule`, `SDLModule` and `Vulkan::Headers`; every game executable links it with `WHOLE_ARCHIVE` (`be_add_game_executable`).

Against SDL GPU on macOS it is ahead on many small batches and behind on overdraw, otherwise equal; it alone times the GPU. It stays beside SDL GPU as its equal, by the owner's decision (`.claude/rules/rendering-module.md`, "The window backends").

## Components (`src/CoreVulkan/`)

| Class | Role |
|-------|------|
| `VulkanRendererBackend` | `IRenderer`: frame lifecycle, command buffers, per-frame sync (`kMaxFramesInFlight = 2`), ImGui backend. `GetOutputWidth/Height()` is the extent of the open pass (swapchain or offscreen target); every 2D draw arrives as a batch in output pixels and is drawn over the backend's own `IGpuDevice` ("2D draws"); `WaitIdle()` is `vkDeviceWaitIdle` (a no-op once the device is destroyed) |
| `VulkanDevice` | Instance, GPU pick, logical device. Two-step init: `InitializeInstance()`, then `InitializeDevice(surface)` (the surface needs the instance). Without a window: `InitializeHeadlessInstance()` (portability enumeration where offered, else MoltenVK is not listed) and `InitializeHeadlessDevice()` with one of `ListGraphicsDevices()` (no swapchain extension, present family = graphics family); of their `VulkanDeviceError`s only `NoDriver` lets a test skip. Memory-type lookup and single-time command helpers (`BeginSingleTimeCommands` gives a null handle and `EndSingleTimeCommands` gives `false` after a logged failure, and the upload then fails the texture) |
| `VulkanSwapchain` | Swapchain, image views, framebuffers and the render pass. `AcquireNextImage` / `Present` return a `SwapchainStatus` (made by `ClassifyResult`). `Recreate(device, surface, pixelWidth, pixelHeight)` builds a new swapchain from the old one (`oldSwapchain`) and destroys the old objects only after the new ones exist; it returns a `SwapchainRecreateResult`: `ZeroExtent` (minimized) touches nothing and `Failed` is logged. The caller does `vkDeviceWaitIdle` first. The **render pass is created once and kept**: ImGui's pipeline was built against it, the pipelines of `Gpu/` draw in it and the colour space follows its format, so a recreated swapchain must have the same image format (`ChooseSurfaceFormat` prefers the current one); a surface that no longer offers it (a move to another display) makes `Recreate` fail with a logged error, the frame is skipped and a later one tries again after `kRecreateFailedSleepMs` |
| `VulkanSwapchainPolicy.h` | The decisions around the swapchain as pure, header-only functions: `ClassifyResult`, `ActionAfter(stage, status)`, `IsMinimized`, `NeedsRecreate` (compares the window's pixel size with the size last *asked* for, not the extent the surface gave back, so a fixed other extent does not rebuild every frame), `ChooseExtent`, `ChooseSurfaceFormat`, `ChoosePresentMode(modes, uncapped)` (MAILBOX else FIFO; uncapped, as `--hidden-window` asks, takes IMMEDIATE first), `IsSrgbFormat`, `ChooseImGuiColorMode`, `ImGuiViewportFormat` ("ImGui colour") |
| `VulkanFramePolicy.h` | What a frame does about the result of its own calls (`vkWaitForFences`, begin and end of the command buffer, `vkResetFences`, `vkQueueSubmit`) as pure, header-only functions: `StepAfter(VkResult)` gives a `FrameStep` (`CORE_ENUM`: `Proceed`, `Skip`, `DeviceLost`), `IsNewFailure` decides what is logged, and `kFenceTimeoutNs` is the finite wait for a slot's fence. |
| `VulkanGpuTimer`, `VulkanTimestampPolicy.h` | `FrameStats::gpuMs`: two timestamps per frame slot, around everything its command buffer records (offscreen passes, not texture uploads); the start is written at the colour output stage, where the submit waits for the swapchain image. The policy is the pure arithmetic and `IsNewSpan`: KosmicKrisp may answer with success and an earlier frame's stamps, a frame without a value. A device that cannot time: one info line, no timer |
| `VulkanPipelineState` | `CreateGraphicsPipeline(...)`: the one place that makes the shader modules and the state of every pipeline: triangle list, dynamic viewport and scissor, one sample, one blend attachment (none, nor a fragment stage, for depth alone). A pipeline passes its stages (`VulkanShaderStage`: SPIR-V and the specialization of the stage), vertex input, layout and what differs (`VulkanRasterState`, the `BlendMode` among it). Alpha blends as "over", so a translucent draw into an offscreen target, which `ImGui::Image` samples with blending, leaves no hole; on the opaque swapchain alpha is not seen |
| `VulkanTexturePipeline` | What a texture is bound with, no pipeline: the set layout, the one trilinear clamp-to-edge sampler of every texture set, and the descriptor pools (depth textures use them too): `kSetsPerPool` sets each, a full pool is followed by a new one, and `AllocateDescriptorSet` returns the pool with the set |
| `VulkanGeometryBuffer` | The memory of geometry that lives for one frame (`SetFrameGeometry()` of the device, which the 2D batches go through): a list of host-visible, coherent, persistently mapped buffers **per frame in flight**. `Allocate()` hands out a piece, the slot is rewound after its fence was waited on, and a full buffer is followed by a new one instead of being resized, so a recorded draw never points at memory that moved |
| `VulkanTextureUpload` | Pixels in memory to a `VulkanTexture` (staging buffer, device-local image, view, descriptor set, one single-time command buffer). Mip levels (`TextureMips`) are built by `MipChain` on the CPU; targets have one level. The image is `R8G8B8A8_SRGB`, `R8G8B8A8_UNORM` for `TexelContent::Data`. Shared by `VulkanTextureLoader` (pixels decoded from a file), `CreateTexture()` and `CreateDataTexture()`; main thread only |
| `VulkanTexture` | `ITexture`: image + memory + view + descriptor set (set 0), freed to the pool it came from. Destroy it only when the GPU is idle; it has no sampler of its own. The texture pipeline tracks it, and its `Destroy()` takes the objects of one still held |
| `VulkanTextureLoader` | `IResourceLoader` for `.bmp .png .jpg .jpeg`; `CanLoad` is true **only while the active renderer is the Vulkan backend**. It decodes the file to R,G,B,A bytes, as `VK_FORMAT_R8G8B8A8_SRGB` reads them, and `VulkanTextureUpload` uploads them |
| `VulkanRenderTarget` | `IRenderTarget`: offscreen target; `GetImGuiTextureId()` is a `VkDescriptorSet` from `ImGui_ImplVulkan_AddTexture`, null without a window |
| `VulkanOffscreenOutput` | The back buffer without a window ("Offscreen"): one `B8G8R8A8_SRGB` image, its render pass and framebuffer |
| `Gpu/` | The `IGpuDevice`, which draws 2D and 3D, and every render pass of the backend: `Gpu/CLAUDE.md` |

## Frame lifecycle

With a window, driven by events, not by direct calls:

1. `RenderEvents::NewFrameEvent` → `AcquireFrame()`: first it follows the window. It reads `SDL_GetWindowSizeInPixels`, and `NeedsRecreate(...)` compares it with the pixel size the swapchain was last created for; a `SDLEvents::WindowEvent` of type resized or pixel-size-changed, a suboptimal result and an out-of-date result mark the swapchain dirty as well, and the per-frame compare is the safety net for a driver that reports nothing. Then it acquires the image and opens the command buffer. The fence wait and each `AcquireNextImage` call run inside a `FrameStage::Wait` scope (carved out of `Other`; zones `Vulkan::WaitFence`, `Vulkan::AcquireImage`). Between the two the slot's timestamps are read without a wait flag, so `gpuMs` is two frames old. This happens before any pass opens, so `ViewportWidget` can insert an offscreen pass first.
   - **Minimized** (a pixel size of zero): the frame is skipped, nothing is reset or recorded, and the thread sleeps `kMinimizedSleepMs`, so the loop does not spin.
   - **One place for the results:** `HandleSwapchainStatus(status, stage)` reads the result of every acquire and present through `ActionAfter`. An out-of-date acquire signaled nothing, so the swapchain is rebuilt at once and the acquire is tried once more in the same frame (if that fails too the frame is skipped and the swapchain stays dirty). A suboptimal acquire signaled its semaphore, so the frame goes on and is submitted, and the swapchain is rebuilt at the start of the next one. A present that is out of date or suboptimal only marks it dirty (the frame was submitted). Any other result is logged (an acquire that fails this way also skips the frame).
   - **A skipped frame records nothing:** `_frameAcquired` stays false, `EndFrame()` does nothing, no pass opens, every draw and `OnImGuiRender()` are dropped, `SetRenderTarget()` returns (so a viewport draws nothing either, and `UnsetRenderTarget()` is a no-op), and `Present()` presents and advances the frame slot only after a real submit.
   - **Semaphores:** image-available semaphores and fences are per frame slot; **render-finished semaphores are per swapchain image** (`_currentImageIndex` signals in the submit and waits in the present): a present holds its wait semaphore until that image is acquired again. `RemakeRenderFinishedSemaphores()` makes them in `Initialize()` and after every successful `Recreate` (the count may change); on failure the frame is skipped and the swapchain stays dirty.
   - **Checked results, a fence that cannot hang:** the wait on the slot's fence is finite (`kFenceTimeoutNs`; a timeout skips the frame). The fence is **reset in `EndFrame()`, just before the submit** that signals it, never in `AcquireFrame()`, so a frame that fails before the submit leaves it signaled. `vkBeginCommandBuffer`, `vkEndCommandBuffer`, `vkResetFences` and `vkQueueSubmit` are checked (`StepAfter`); a failure is logged once per cause and streak, and `AbandonFrame()` closes the frame without a submit: the slot does not advance, the swapchain is marked dirty (it releases the held image), and after `vkDeviceWaitIdle` the slot's image-available semaphore (still signaled) and fence are made again. `VK_ERROR_DEVICE_LOST` is terminal: logged once, `_deviceLost` is set and every later frame is skipped as when minimized; only `Destroy()` is left.
2. `BeginFrame(color)` (`Application`, right after `NewFrameEvent`) only keeps the colour. The **swapchain pass opens lazily**, at the first draw, batch submit or ImGui render, at the latest in `Present()` (an empty frame clears too): `SetRenderTarget` asserts that no 2D pass is open and the editor's viewport draws offscreen first. It has two forms: it **clears** an image nothing wrote this frame, and **loads** one a GPU pass wrote after ending the 2D pass (`Gpu/CLAUDE.md`, "Frame integration"), so 3D with no 2D after it is presented as drawn.
3. `SetRenderTarget` / `UnsetRenderTarget` open and close an offscreen pass, which may come first; a GPU pass suspends it (`Gpu/CLAUDE.md`, "Targets").
4. `RenderPresentEvent` → end the pass, submit, present. An offscreen pass still open at `Present()` is logged once and closed (`UnsetRenderTarget()`): else the window freezes.

No gtest drives the window ("Checking by hand").

ImGui goes through `ImGuiInit/NewFrame/Render/ShutdownEvent` like the SDL backend. `ApplicationCleanUpEvent` calls `Destroy()`.

### Colour space

Every colour the engine hands a backend (a rect, a texture tint, a vertex colour of `DrawGeometry()`, the clear colour) is an sRGB value, as on SDL. The swapchain and the offscreen targets are sRGB attachments that encode on write, so `Initialize()` decides once (`_linearColors = IsSrgbFormat(swapchain format)`) and tells the 2D painter for every target (render targets share the format); the clear colour is made linear on the CPU (`SrgbToLinear`). Blending happens in linear space, so translucent colours differ a little from SDL's. The swapchain pass takes the colour of `BeginFrame()`; `Clear(color)` is for the next offscreen pass, which takes it and the colour goes back to opaque black (`VulkanFramePolicy::ClearColorSlot`).

### ImGui colour

ImGui's vertex colours are sRGB values, but the swapchain is an sRGB attachment and encodes on write, so unchanged colours come out washed out. `OnImGuiInit` asks `ChooseImGuiColorMode(swapchain format)`: for an sRGB swapchain (`Linearize`) it gives the backend `shaders/imgui.vert.glsl` (`CustomShaderVertCreateInfo`), the stock vertex shader with the colour turned linear (alpha untouched, same interface, so the stock fragment shader stays). `imgui_impl_vulkan` builds **one** shader pair for the main pipeline and the floating-window pipeline, so the floating windows ask for `ImGuiViewportFormat` (`B8G8R8A8_SRGB`) through `PipelineInfoForViewports.PipelineRenderingCreateInfo` (read even with `UseDynamicRendering` off). Any other swapchain format (`Direct`) leaves the stock shader. Sampled `*_SRGB` textures (`ImGui::Image`) are decoded by the sampler and come out unchanged.

## Checking by hand

`BagiStressControlSmoke` draws in hidden windows, unvalidated. Run `BagiStress` (or a game) with `VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation` (see "Looking at the pixels") and read stderr:

- Maximize, restore, minimize and drag-resize (slowly and fast, both axes): the picture refills the window with no stretch, no frozen frame, no validation errors, no CPU spin while minimized, no crash on exit.
- GPU time: on `BagiStress --control --hidden-window --backend=vulkan`, `frame_stats` has `gpuMs` above 0 in frames with a value, growing with `--stress-count`; a vsynced trivial scene stays far below the frame period.
- HiDPI (the window config asks for `SDL_WINDOW_HIGH_PIXEL_DENSITY`; also move the window between a Retina and another display): the swapchain is twice the window size in units and follows the display, the picture is sharp; a click on a board cell, a canvas button and, in a game with a view size, a tile hits the right target, also at the edges of the window.
- Editor mode (Ctrl+Shift+E, Debug build): a docked panel and a floating window show the same `ImGuiTheme` colours (a screenshot pixel of a docked panel matches `panelBg`), a viewport picture is as bright as in the game, and on Retina panels and fonts are not doubled.

## Offscreen

`InitializeOffscreen(width, height, adapter)` starts the backend with no window, surface or swapchain (`adapter` indexes `VulkanDevice::ListGraphicsDevices()`); the error says whether there was no driver. For `BagiVulkanTests`; no application run uses it.

- No event and no ImGui: the caller runs `BeginFrame()` (which acquires the frame), draws, then `Present()`. The submit has no semaphores.
- The "swapchain pass" is the pass of the `VulkanOffscreenOutput`; the frames in flight share its image, so a barrier precedes the first pass of a frame.
- `Destroy()` is safe after a failed start (call it then) and leaves the object able to start again. Release targets before it; a texture or GPU resource still held is harmless: its Vulkan objects are gone.

## Capture

`RequestCapture()` serves both outputs: the next submitted frame copies its back buffer after its last pass (`VulkanReadback`), and `Present()` waits for that submit and calls back with the `PixelBuffer` before it presents (a stall). A skipped frame keeps the request; a replaced one and one pending at `Destroy()` get an error. A window's picture is opaque; a surface without the transfer-source usage, or in a format other than 8-bit BGRA or RGBA, is refused at once (`ChooseCaptureOrder()`).

`RequestTargetCapture()` takes the same path for a render target: at its size, its alpha as stored, whatever the surface allows; a target nothing has written (`IsWritten()`) is an error. The request holds the target, which must not outlive the backend or ImGui's: `Destroy()` releases it with the device alive, and the ImGui shutdown first answers the request with an error.

## 2D draws

`Initialize()` turns the `IRenderer` batcher on. `SubmitBatch()` is the only 2D draw, for a batch and for a draw made at once (`.claude/rules/rendering-module.md`, "The minimum of a backend"): the backend's `GpuPainter2D` (`BECore/Renderer/Gpu/`) records it through the backend's `IGpuDevice` into the open 2D pass (`Gpu/CLAUDE.md`, "Frame integration"), with the clip as the scissor, resolved at submission (the renderer flushes before every clip change). `PrepareDraw()` opens the 2D pass at a draw and refuses it without one or with a clip outside the output, so a skipped frame counts nothing. What the painter bound is forgotten when the backend opens another 2D pass or records natively into one (ImGui); a new native recording marks the same (`_painterNeedsNewPass`). The flush points of the rendering rule and `WaitIdle()` keep a batch out of another pass; `Destroy()` drops it and releases the painter before the device, and the device before the texture pipeline.

## Looking at the pixels

The control API's `screenshot` shows the window's frame ("Capture"). `python3 tools/stress/qa/vulkan_look.py --exe <BagiStress> --scene rmlui --count 60 --out <dir outside the repository>` runs the game in a window (needs a display) with the SDK's validation and screenshot layers (`VK_LAYER_PATH`, `VK_SCREENSHOT_*`): it prints the validation lines and the `<frame>.ppm` files.

## Build

- **Loader:** Windows links `vulkan-1.lib` from `VULKAN_SDK` when set and present, else from `external/Vulkan-Loader/Windows/Lib`. macOS requires `external/Vulkan-Loader/macOS/lib/libvulkan.1.dylib` and fails configure without it. Linux uses the system loader. `*.dll` files are git-ignored; populate them as described in `external/Vulkan-Loader/README.md`. `VULKAN_SDK` is a per-machine cache value, override it in `CMakeUserPresets.json`.
- **Shaders:** `shaders/<name>.<stage>.glsl` → `glslc` → `.spv` → `cmake/SpvToHeader.cmake` → `<name>_<stage>_spv.h` (a `constexpr uint32_t` array in the build directory). A new shader is a `compile_shader` line in `CMakeLists.txt` (`compile_slang_shader` for an entry point of a `.slang` file of `BECore/Renderer/Render3D/Shaders/`, by `slangc`) plus its header in the `VulkanShaders` target's `DEPENDS`. Both compilers come from `VULKAN_SDK`, else `PATH` (`slangc` is looked up by `cmake/BagiShaders.cmake`); do not pre-set `_GLSLC` to `""` (the search is then skipped).
- The target needs `IMGUI_VULKAN_AVAILABLE=1` consistent with `BECoreModule` because it reuses its PCH.

## Rules

- Keep Vulkan types inside this module. `BECore` headers only see `IRenderer` / `ITexture` / `IRenderTarget`; backend handles do not appear in scene or component APIs.
- A new `IRenderer` capability is added to the interface first and implemented in both backends (rendering rule).
- Add a new Vulkan class to `CoreVulkan/` and let `GLOB_RECURSE` pick it up; re-run `cmake --preset ...`.
