# Vulkan Module Guidelines

## Overview

`VulkanRendererBackend` implements `IRenderer` (rules shared with the backends: `.claude/rules/rendering-module.md`). It is selected by `renderer="VulkanRendererBackend"` in `config/ApplicationConfig.xml`; the window itself still comes from `SDLMainWindow` (`SDL_WINDOW_VULKAN` in `config/SDLWindowConfig.xml`). It stays beside SDL GPU as its equal, by the owner's decision (the same rule, "The window backends").

**Where to look** (`src/CoreVulkan/`): the header of each class holds its contract. What needs no device is pure, header-only functions, tested without one: `VulkanSwapchainPolicy.h`, `VulkanFramePolicy.h`, `VulkanTimestampPolicy.h`. The `IGpuDevice`, which draws 2D and 3D, and every render pass of the backend: `Gpu/CLAUDE.md`.

## Lifetime and threads

- Every GPU call is a main-thread call.
- **`VulkanDevice`:** without a window there is no swapchain extension, and of the `VulkanDeviceError`s only `NoDriver` lets a test skip.
- **Apps hold no spare `VkInstance`.** This backend and `SdlGpuRendererBackend` drop the last one in `Destroy()`, so the loader unloads the drivers while the process runs on. The GPU tests, which make and drop instances over and over, crash without holding one (`.claude/rules/tests-module.md`, "GPU tests"); an app drops only a few: this backend one, on the way out, and SDL GPU also makes and drops instances while it probes at start. `tools/stress/qa/exit_loop.py` is the check to run again after a change of the shutdown order, of a backend's start or of a graphics driver.
- **Uploads** are not batched with the frame: a copy cannot be recorded inside the open render pass. A vertex or index buffer submits its copy and nothing waits: the barrier in it orders it before the draws of every later submit, and the retire queue holds what it reads (`Gpu/CLAUDE.md`, "Release"). A texture waits for its own: `EndSingleTimeCommands` waits on a fence of its own submit, which signals after every earlier submit on the graphics queue, so the frames in flight are waited for too; without a fence, or after a fence wait that did not end, it falls back to `vkQueueWaitIdle`, since the caller frees its staging buffer at once, and an idle queue has run the upload.
- **The swapchain's render pass is created once and kept:** ImGui's pipeline was built against it, the pipelines of `Gpu/` draw in it and the colour space follows its format. So a recreated swapchain must have the same image format; a surface that no longer offers it (another display) makes `Recreate` fail with a logged error, the frame is skipped and a later one tries again.
- **Textures** may be released at any point of a frame, with no `WaitIdle()`: their Vulkan objects are retired (`Gpu/CLAUDE.md`, "Release"). A cooked file's texture has the file's own levels and its block format (sRGB); pixels get the `MipChain` the caller built. On an Intel device an uncompressed one is made with colour attachment usage too (`GetSampledImageExtraUsage()`): the driver shows wrong mip levels of some widths without it.
- **Pipelines** blend alpha as "over", so a translucent draw into an offscreen target, which `ImGui::Image` samples with blending, leaves no hole.

## Frame lifecycle

With a window, driven by events, not by direct calls:

1. `RenderEvents::NewFrameEvent` → `AcquireFrame()`: it first follows the window. `NeedsRecreate(...)` compares the window's pixel size with the size the swapchain was last created for; a resized or pixel-size-changed window event, a suboptimal result and an out-of-date result mark the swapchain dirty as well, and the per-frame compare is the safety net for a driver that reports nothing. Then it acquires the image and opens the command buffer, before any pass, so `ViewportWidget` can insert an offscreen pass first.
   - **Minimized** (a pixel size of zero): the frame is skipped, nothing is reset or recorded, and the thread sleeps, so the loop does not spin.
   - **One place for the results:** `HandleSwapchainResult(result, stage)` reads every acquire and present through `ActionAfter`. An out-of-date acquire signaled nothing, so the swapchain is rebuilt at once and the acquire is tried once more in the same frame (if that fails too, the frame is skipped and the swapchain stays dirty). A suboptimal acquire signaled its semaphore, so the frame goes on and is submitted, and the swapchain is rebuilt at the start of the next one. A present that is out of date or suboptimal only marks it dirty (the frame was submitted). A lost device is terminal here too. Any other failure is logged once per streak, which a present that works ends, and sleeps (an acquire that fails this way also skips the frame; a present that fails this way marks the swapchain dirty too, since its image stays acquired and its semaphore signaled).
   - **A lost surface** (acquire, present or the query of a rebuild): the next frame destroys the swapchain and the surface, makes a surface again, checks that the present queue can use it and builds the swapchain in the format of the render pass, which stays. While that fails the next frame tries again, and each cause is logged once.
   - **No swapchain:** a surface of zero extent at the start (a window that starts minimized) gives the render pass only, and a failed rebuild leaves none once `vkCreateSwapchainKHR` retired the old one (a retired handle may not be passed again). Both are dirty, so no frame acquires until a rebuild is done.
   - **A skipped frame records nothing:** `_frameAcquired` stays false, `EndFrame()` does nothing, no pass opens, every draw and `OnImGuiRender()` are dropped, `SetRenderTarget()` returns (so a viewport draws nothing either, and `UnsetRenderTarget()` is a no-op), and `Present()` presents and advances the frame slot only after a real submit.
   - **Semaphores:** image-available semaphores and fences are per frame slot; **render-finished semaphores are per swapchain image**, since a present holds its wait semaphore until that image is acquired again. They are made at the start and after every successful `Recreate` (the image count may change); on failure the frame is skipped and the swapchain stays dirty.
   - **A fence that cannot hang:** the wait on the slot's fence is finite (a timeout skips the frame), and much longer without a window (`FenceTimeoutNs()`), where a dropped frame is a lost picture and nobody waits at a frozen screen. The fence is **reset in `EndFrame()`, just before the submit** that signals it, never in `AcquireFrame()`, so a frame that fails before the submit leaves it signaled.
   - **Checked results:** the command buffer's begin and end, the fence reset and the submit go through `StepAfter`. A failure is logged once per cause and streak, and `AbandonFrame()` closes the frame without a submit: the slot does not advance, the swapchain is marked dirty (which releases the held image), and after `vkDeviceWaitIdle` the slot's image-available semaphore (still signaled) and fence are made again.
   - `VK_ERROR_DEVICE_LOST` is terminal: logged once, `_deviceLost` is set and every later frame is skipped as when minimized; only `Destroy()` is left. A capture is answered with an error, a pending one at the next `Present()` or request and not from inside the frame call that found the loss, since its callback may destroy the backend.
2. `BeginFrame(color)` only keeps the colour. The **swapchain pass opens lazily**, at the first draw, batch submit or ImGui render, at the latest in `Present()` (an empty frame clears too), so an offscreen pass, such as the editor viewport's, may come first at no cost. It has two forms: it **clears** an image nothing wrote this frame, and **loads** one an earlier pass of the frame wrote and left for a GPU pass or a render target (`Gpu/CLAUDE.md`, "Frame integration"), so 3D with no 2D after it is presented as drawn.
3. `SetRenderTarget` / `UnsetRenderTarget` open and close an offscreen pass, which may come first; over an open pass, of the back buffer or of another target, it ends that pass first. A GPU pass suspends it (`Gpu/CLAUDE.md`, "Targets"). The rules of the target, clear and capture calls are `GpuOutputState`'s (`BECore/Renderer/Gpu/`).
4. `RenderPresentEvent` → end the pass, submit, present. An offscreen pass still open at `Present()` is logged once and closed, else the window freezes.

**A frame in two submits.** ImGui submits its windows outside the main one itself, right after `ImGuiRenderEvent` and so long before `Present()`, and they sample render targets. So when such a window exists and the frame recorded a pass on a target, `OnImGuiRender()` submits the command buffer so far (no semaphore, no fence: the slot's fence of the last submit covers it) and records on in the slot's second buffer. A frame that already wrote the swapchain image is not split, since the first submit does not wait for the acquire; a floating window then shows the targets as they were before the frame. A target of `CreateRenderTarget()` is opaque black in the sampled layout from its creation on, since a minimized main window records nothing while a floating one still samples it. That clear is a submit of its own that nobody waits for: its fence, not a frame's, holds the target's objects in the retire queue. A target of `CreateColorTarget()` is not cleared: ImGui never samples it, and no pass may sample it unwritten.

`ApplicationCleanUpEvent` calls `Destroy()`. No gtest drives the window ("Checking by hand").

### Colour space

Every colour the engine hands a backend is an sRGB value, as on SDL. The swapchain and the offscreen targets are sRGB attachments that encode on write, so `InitializeFrameResources()` decides once from the back buffer format, with a window and without one (`_linearColors = IsSrgbFormat(GetBackBufferFormat())`), and tells the 2D painter for every target (render targets share the format); the clear colour is made linear on the CPU. Blending happens in linear space, so translucent colours differ a little from SDL's.

### ImGui colour

ImGui's vertex colours are sRGB values, so on an sRGB swapchain they would come out washed out: the ImGui backend is then given `shaders/imgui.vert.glsl`, the stock vertex shader with the colour turned linear (`ChooseImGuiColorMode()`). The floating windows must end in the same colour pipeline (`ImGuiViewportFormat`), asked through `PipelineInfoForViewports.PipelineRenderingCreateInfo`, which is read even with `UseDynamicRendering` off. Sampled `*_SRGB` textures (`ImGui::Image`) come out unchanged.

## Checking by hand

`BagiStressControlSmoke.vulkan` draws in hidden windows, unvalidated. Run `BagiStress` (or an app) with `VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation` (see "Looking at the pixels") and read stderr:

- Maximize, restore, minimize and drag-resize (slowly and fast, both axes): the picture refills the window with no stretch, no frozen frame, no validation errors, no CPU spin while minimized, no crash on exit.
- GPU time: on `BagiStress --control --hidden-window --backend=vulkan`, `frame_stats` has `gpuMs` above 0 in frames with a value, growing with `--stress-count`; a vsynced trivial scene stays far below the frame period.
- HiDPI (also move the window between a Retina and another display): the swapchain is twice the window size in units and follows the display, the picture is sharp and the UI keeps its size in window units; a click on a board cell, a canvas button and, in an app with a view size, a tile hits the right target, also at the edges of the window.
- Editor mode (Ctrl+Shift+E, Debug build): a docked panel and a floating window show the same `ImGuiTheme` colours, a viewport picture is as bright as in the app, and on Retina panels and fonts are not doubled, while the viewport stays one pixel per ImGui unit.

## Offscreen

`InitializeOffscreen(width, height, adapter)` starts the backend with no window, surface or swapchain; the error says whether there was no driver. For `BagiVulkanTests`; no application run uses it.

- No event and no ImGui: the caller runs `BeginFrame()` (which acquires the frame), draws, then `Present()`. The submit has no semaphores.
- The "swapchain pass" is the pass of the `VulkanOffscreenOutput`; the frames in flight share its image, so a barrier precedes the first pass of a frame.
- `Destroy()` is safe after a failed start (call it then) and leaves the object able to start again, after a lost device too. A target, texture or GPU resource still held is harmless: its Vulkan objects are gone.

## Capture

`RequestCapture()` serves both outputs: the next submitted frame copies its back buffer after its last pass (`VulkanReadback`), and `Present()` waits for that submit and calls back with the `PixelBuffer` before it presents (a stall). A skipped frame keeps the request; a replaced one and one pending at `Destroy()` get an error. A window's picture is opaque; a surface without the transfer-source usage, or in a format other than 8-bit BGRA or RGBA, is refused at once (`ChooseCaptureOrder()`).

`RequestTargetCapture()` takes the same path for a render target: at its size, its alpha as stored, whatever the surface allows; a target nothing has written (`IsWritten()`) is an error. The request holds the target until it is answered: `Destroy()` answers a pending one with an error, and so does the ImGui shutdown with a target's, since the editor whose picture it was ends there.

## 2D draws

`Initialize()` turns the `IRenderer` batcher on. `SubmitBatch()` is the only 2D draw, for a batch and for a draw made at once (`.claude/rules/rendering-module.md`, "The minimum of a backend"): the backend's `GpuPainter2D` (`BECore/Renderer/Gpu/`) records it through the backend's `IGpuDevice` into the open 2D pass (`Gpu/CLAUDE.md`, "Frame integration"), with the clip as the scissor, resolved at submission (the renderer flushes before every clip change). A skipped frame counts nothing. `Destroy()` drops the batch, then releases the painter before the device, and the device before the texture pipeline, whose set layout and descriptor pools both use.

## Looking at the pixels

The control API's `screenshot` shows the window's frame ("Capture"). For pictures that owe nothing to it, `python3 tools/stress/qa/vulkan_look.py --exe <BagiStress> --scene rmlui --count 60 --out <dir outside the repository>` runs the app in a window (needs a display) with the SDK's validation and screenshot layers and prints the validation lines and the picture files.

## Build

- **Loader:** Windows takes it from `VULKAN_SDK`, else from `external/Vulkan-Loader/`; macOS only from the vendored folder; Linux uses the system's. `*.dll` files are git-ignored: `external/Vulkan-Loader/README.md`.
- **Shaders:** the engine's own come at run time from `CoreManager::GetShaderLibrary()` (`Gpu/CLAUDE.md`, "Shader table"). The one build step left is `shaders/imgui.vert.glsl`, the vertex shader `imgui_impl_vulkan` takes as it is: `glslc` (from `VULKAN_SDK`, else `PATH`; do not pre-set `_GLSLC` to `""`) and `cmake/SpvToHeader.cmake`. A test starts `EngineEnvironment::EnsureCoreServices()` first (the library needs the file system); without `slangc` a pipeline of an uncooked shader is refused.
- The target needs `IMGUI_VULKAN_AVAILABLE=1` consistent with `BECoreModule` because it reuses its PCH.

## Rules

- Keep Vulkan types inside this module. `BECore` headers only see `IRenderer` / `ITexture` / `IRenderTarget`; backend handles do not appear in scene or component APIs.
- A new `IRenderer` capability is added to the interface first and implemented in each backend where supported (rendering rule).
