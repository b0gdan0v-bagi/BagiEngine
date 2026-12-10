# SDL Module Guidelines

## Overview

SDL3: window, input events and the SDL renderer backend. `Vulkan` is the alternative backend; both implement `BECore/Renderer` (`.claude/rules/rendering-module.md`).

The web (Emscripten) has no Vulkan: the window config and the renderer come from the overlay `web/config/` (`ApplicationConfig.xml` with `WebGlRendererBackend`, `SDLWindowConfig.xml` without `SDL_WINDOW_VULKAN`), a root of `src/main.cpp` (`BAGI_WEB_ROOT`) over the game's `config/` and under its `web/config/`. A renderer name that no backend registers (`VulkanRendererBackend` in a build without `ENGINE_WITH_VULKAN`) is a logged error of `SDL3ApplicationFabric::Create`. Details: "Web build".

## Key Components

| Component | Purpose |
|-----------|---------|
| `SDL3ApplicationFabric` | `IApplicationFabric`: takes the reflected `ApplicationConfig` (`Create(const ApplicationConfig&, const ApplicationOptions&)`) and creates the window from the config file named by `path` (an empty `path` is a logged error), the renderer named by `renderer` (default `SDLRendererBackend`, also when `renderer` is empty or the run is headless) and the events provider; `options.backend` overrides the renderer name (see "Headless and screenshots") |
| `SDLMainWindow` | `IMainWindow` implementation; window only, the renderer is separate. `SetHeadless(true)` before `Initialize()` makes it a headless window, which answers size, density and safe area from its simulation (see "Headless and screenshots"). A real window's size, density, display scale and safe area are read live and fall back to the config's size or the neutral values of `IMainWindow` when SDL cannot tell; see "Input and window metrics" |
| `SDLRendererBackend` | `IRenderer` implementation on the SDL renderer; owns the ImGui SDL backends. `GetOutputWidth/Height()` is `SDL_GetCurrentRenderOutputSize`; draws arrive ready-made (`.claude/rules/rendering-module.md`, "The minimum of a backend"), a textured draw sets tint and blend mode only on a change ("Mip levels"); a turned texture made at once is `SDL_RenderTextureRotated`; the clip stack goes to `SDL_SetRenderClipRect` (grown to whole pixels); `CreateTexture()` makes static `RGBA32` textures ("Mip levels"); geometry is `SDL_RenderGeometryRaw` over scratch arrays kept between calls; SDL only queues it, the software renderer rasterizes at the present (`.claude/rules/ui-shapes.md`); `GetGeometryDetail()` is `Reduced` on the software renderer; capture: "Headless and screenshots"; batching: "Batching"; `CreateRenderTarget()`: "Render targets" |
| `SDLEventsProvider` | SDL event polling and conversion to engine events; see "Input and window metrics" |
| `SDLFrameWaiter` | the main loop's `IFrameWaiter` (`BECore/Time/CLAUDE.md`, "The loop"), attached by `SDLEventsProvider`. It flushes the poll sentinel an SDL wait leaves, at which the next `SDL_PollEvent` loop would stop before the input |
| `SDLScreenshot` | `EncodePng()` (scale down, PNG in memory) and `RegisterScreenshotControl()`: the `screenshot` method of the control API |
| `SDLRenderTarget` | `IRenderTarget` over a `SDL_TEXTUREACCESS_TARGET` texture (the ImGui texture id is the `SDL_Texture*`); the renderer lists the live ones and releases their texture in `Destroy()`, so a target may outlive it |
| `SDLTexture` / `SDLTextureLoader` | `ITexture` implementation and its `IResourceLoader` |
| `ImageFile` | `IsImageFileExtension()`: the loaders' extensions. Straight RGBA: `ReadImageFile()`, `DecodePngImage()` (a peer's bytes), `DecodePngOrJpegImage()` (a model's); memory bounded by the sides. PNG: `stb_image`, as Apple's SDL_image premultiplies alpha |
| `SDLWindowConfig` | Window settings (`config/SDLWindowConfig.xml`: size, `windowFlags`, an optional `title`; the shipped file asks for `SDL_WINDOW_HIGH_PIXEL_DENSITY`) |
| `SDLWebCanvas` | `FitWindowSize()` and `SafeAreaFromInsets()` (pure, every platform) and, Emscripten only, `WebCanvas` (page size and insets; `SDLMainWindow` owns one); see "Web build" |
| `SDLAudioBackend` | `BECore/Audio/CLAUDE.md` |
| `SDLClipboard` | `SDLClipboardBackend` and the pure `IsPasteShortcut`; `BECore/Clipboard/CLAUDE.md` |
| `SDLWebPost` | `WebPostStart()` / `WebPostPoll()`: a text POST to a path of the page's own origin, answered by polling; a build outside the browser says "unavailable"; see "Web build" |
| `SDLWebTextInput` | the browser's keyboard for a field of a touch page; see "Web build" |
| `SDLWebDownload` | `WebDownloadStart()` (a Blob of a `HEAPU8.slice` copy and a clicked temporary link) and `IsWebDownloadNameValid()`; split as `SDLWebPost` |
| `SDLUtils` | Shared SDL helpers |

`IMainWindow`, `MainWindowManager` and `MainWindowAccessor` live in `BECore/MainWindow/`, not here.

**Window title.** `Application` calls `IMainWindow::SetTitle()` with `ComposeWindowTitle` (`BECore/MainWindow/WindowTitle.h`, pure) after `GameManager::Initialize()` and when the game's name or the run mode changes: editor `<Game> — BagiEngine Editor`; game mode the `title` of a game's own `SDLWindowConfig.xml`, else the game's name, else `BagiEngine`.

## Best Practices

- Forward declare SDL types in headers.
- Do not poll SDL events outside `SDLEventsProvider`; engine-facing code uses `IRenderer` / `ITexture`, never raw SDL handles.

## Headless and screenshots

`--headless` (`ApplicationOptions::headless`, set by `Application` from `ControlSettings`; `Control/CLAUDE.md`) runs a game with no window at all:

- `SDLMainWindow` sets the hint `SDL_HINT_VIDEO_DRIVER` to `dummy` before `SDL_Init` (reset on `Destroy()`) and takes `SDL_WINDOW_VULKAN` out of the flags. The window has the configured size, or the one of `--window` / `--density` / `set_window` (`.claude/rules/control-window-api.md`).
- `SDL3ApplicationFabric` ignores the `renderer` attribute and creates `SDLRendererBackend`, which asks SDL for the `software` renderer when its window is headless. The texture loader follows the renderer (`SDLTextureLoader::CanLoad`).
- The `dummy` driver with the software renderer works on macOS and Windows 11, and the Editor run mode too (`--headless --editor`: ImGui and the viewport target run on it); a hidden `cocoa` window with it does not (`software not available`), and `offscreen` needs OpenGL.
- A headless game has no vsync: on the real clock it draws as fast as it can, so use `--manual-clock`.

**`--hidden-window`** is the other run with no window on the screen, with a real GPU: a borderless, unfocusable utility window that `SDLMainWindow` moves off every display before showing it. Left hidden it is paced at the display's refresh rate whatever the present mode, so an "uncapped" benchmark would measure vsync. `IMainWindow::IsHidden()` is true for such a window (`IsHeadless()` is false). It drops `SDL_WINDOW_MAXIMIZED` and `SDL_WINDOW_HIGH_PIXEL_DENSITY` so the output is the config's size in pixels on every display (`SDLUtils::ApplyStartOptions`, pure), and the fabric calls `IRenderer::SetUncapped(true)`: SDL's renderer turns vsync off. `--backend=` picks the renderer: `sdl-gpu` is `SDLRendererBackend` without `SDL_WINDOW_VULKAN` (it refuses a software renderer), `vulkan` adds the flag and creates `VulkanRendererBackend`, `software` is the headless one. A backend that was asked for and cannot start logs `Backend '<name>' is not available on this machine: <reason>` and the start-up fails (`tools/perf/stress_frames.py` greps that text to skip).

`IRenderer::RequestCapture(callback)` (the window) and `RequestTargetCapture(target, callback)` (a render target) are how pixels leave a renderer (contract: `IRenderer.h`). `SDLRendererBackend` serves either in `PresentFrame()` just before `SDL_RenderPresent` (`SDL_RenderReadPixels`; the back buffer is undefined after it), binding the target for the read.

The `screenshot` method (`RegisterScreenshotControl`, registered by `SDL3ApplicationFabric::Create`) asks for the capture and answers one frame of zero seconds later: on the manual clock a frame of its own, on the real clock the frame being run. It answers a reflected `ScreenshotAnswer` `{height, png_base64, width}`; `maxSize` cuts the longer side, the proportions are kept and a picture is never enlarged.

## Batching

`SDLRendererBackend` turns the `IRenderer` batcher on (`.claude/rules/rendering-module.md`, "Batching"): `SubmitBatch()` is one `SDL_RenderGeometryRaw` (but see "Mip levels") over the scratch arrays shared with an immediate geometry draw (the blend mode is the batch's own; a geometry draw ignores the texture's modulation, so a texture left tinted by an immediate draw does not tint a batch). Every immediate draw, `Clear`, the present (before the capture reads the pixels), the ImGui render, `EndFrame` and the target calls `Flush()` first; `Destroy()` drops the open batch.

**The software renderer batches only what `SDLBatchCaptureTest` proved byte-equal** (`SetBatchOnlyExactDraws`, true by default): a whole-pixel rect with positive size that is opaque, additive or multiplied, and `DrawTransformedRect()`. Drawn at once, because the images differ: a fractional edge, a translucent straight-alpha rect (the triangle blend rounds differently from `SDL_BlendFillRects`), a rect without extent, every textured quad (the texel shrink of "Software rasterizer") and `DrawGeometry()` (`MayGatherGeometry()`). `SetBatchOnlyExactDraws(false)` batches everything there, for the test that compares images; prove a new class with `DifferingPixels()` before `MayGather()` lets it through.

## Mip levels

`SDL_Renderer` has no mipmaps, so `SDLTexture` keeps each level of its `MipChain` as a texture of its own (level 0 is the handle ImGui gets). A draw takes the nearest level (`MipChain::ChooseLevel`) with bilinear filtering and no blend between levels. A quad chooses by its more shrunk axis and scales its source rect to the level; `DrawGeometry` and a batch choose per triangle, one `SDL_RenderGeometryRaw` per run of equal level, in order, still one submission to `RenderCounters`. The software renderer cuts a level's source rect to whole texels: an edge between texels of the level moves, and a part that would span less than one is drawn from a larger level. Render targets have no levels. **Every set of a blend mode or a modulation on a level goes through `SDLMipTextures::ApplyState()` / `ApplyBlend()`**, which call SDL only on a change (each setter is a locked lookup of the texture); a setter elsewhere makes the record lie.

## Render targets

`SetRenderTarget(target)` flushes the open batch (it belongs to the target it was drawn for; `UnsetRenderTarget()` does the same), then `SDL_SetRenderTarget` and a clear with the colour of the last `Clear()` (then opaque black, as Vulkan). `BeginFrame(color)` fills the back buffer; until the present `Clear()` only names the colour of the next target (outside a frame it fills the back buffer). A target of another backend or one whose renderer is gone keeps the back buffer (`LOG_ERROR`). `PresentFrame()` unsets a target left open first: the window is what is presented and what `RequestCapture` reads, so an editor screenshot is the whole window. SDL keeps the clip per target.

## The software present allocates per rotated sprite

`SDL_RenderPresent` of the software renderer allocates **for every rotated sprite in every frame** (`COPY_EX`: `SW_RenderCopyEx` makes up to three surfaces); a sprite with no rotation and no flip is a plain blit. **Nothing cheap on the engine's side:** a flip allocates in `COPY_EX` too and `DrawGeometry` is wrong for a turned texture here (`.claude/rules/rendering-module.md`, "Software rasterizer").

## Input and window metrics

`SDLEventsProvider::ConvertSDLEvent` turns SDL events into `SDLEvents` (`Events/SDLEvents.h`) after emitting each raw as `SDLEventWrapper` (ImGui reads those):

| SDL event | Engine event | Kept back while |
|-----------|--------------|-----------------|
| mouse button down / up, motion, wheel | `MouseButtonDownEvent`, `MouseButtonUpEvent`, `MouseMotionEvent`, `MouseWheelEvent`, **through `UIInput`** (below) | an ImGui context exists and `WantCaptureMouse` |
| finger down / motion / up (a touch screen of a window) | the same four mouse events, each finger with a `which` of its own (`BECore/Input/CLAUDE.md`, "Pointers and touch"); the mouse events SDL synthesizes from touch (`SDL_TOUCH_MOUSEID`) are dropped while SDL sends finger events | the same |
| key down / up | `KeyDownEvent` (key, modifiers, repeat; none while a field has the text focus), `KeyUpEvent`; Cmd+V (Apple) / Ctrl+V (else) also calls `Clipboard::RequestPaste()` | an ImGui context exists and `WantCaptureKeyboard` |
| text input, editing | the text focus (`BECore/Input/CLAUDE.md`, "Text focus"), else `TextInputEvent` (UTF-8, copied) | the same; sent only while text input is on (`StartTextInput`: no autocorrect, no capitals) |
| window resized, pixel size or display scale changed, moved, focus gained / lost, close requested | `WindowEvent`; a close of the main window also emits `QuitEvent` | |
| `SDL_EVENT_WINDOW_SAFE_AREA_CHANGED` | `SafeAreaChangedEvent` (no payload: read `IMainWindow::GetSafeArea()`) | |
| `SDL_EVENT_DISPLAY_ORIENTATION` | `DisplayOrientationChangedEvent` (display id, `SDL_DisplayOrientation`) | |
| render resets, app events, `SDLK_AC_BACK` | `RenderDeviceResetEvent` (raw), then the backend's `DeviceResetEvent`, `DeviceRestoredEvent`; `AppLifecycle` (`mobile/CLAUDE.md`; Back blurs a focused field instead) | |

Mouse positions are in output pixels, not scene units (`Scene::ScreenToSceneX/Y` maps them): SDL reports window units, and the provider multiplies the position of a button, motion (`x`, `y`, `xrel`, `yrel`) and wheel event (`mouse_x`, `mouse_y`; the scroll amount stays) by `IMainWindow::GetPixelDensity()` (1 with no window) before `UIInput` sees it, read per event because a window can move to another display. The raw `SDLEventWrapper` that ImGui reads stays in window units (ImGui scales itself), and so does the viewport-local position of `ViewportWidget` in the editor.

**`UIInput`** (`BECore/Input/UIInput.h`) is the one door for mouse input: the provider and `ViewportWidget` call `DispatchMouseButtonDown/Up`, `DispatchMouseMotion`, `DispatchMouseWheel` and only an event nobody consumed is emitted for game code. Its rules: `BECore/Input/CLAUDE.md`.

**While the game is paused or the scenes are edited** (`PlaySession::DropsGameInput()`; the manual clock is a pause) the provider drops the game-bound branches: mouse (so `UIInput` sees nothing), key and text (a focused field's too); dropped, not queued, so such a click never fires later. Kept: the raw `SDLEventWrapper` (ImGui, `Ctrl+Shift+E` and `Ctrl+Shift+P` read it), `QuitEvent` and the window, safe-area and orientation events. `UIInput` itself is not gated: input injected by the control API (`ui_click`, `click_at`) still works. `ViewportWidget::ForwardMouse` does the same and forgets a press begun before.

`ViewportWidget` (Editor mode) feeds the same door with viewport-local positions: down only while hovered, up and motion also after the pointer leaves (when the press began there), wheel while hovered.

**Window metrics** (`IMainWindow`): `GetWidth()` / `GetHeight()` and `GetSafeArea()` are in window units, `GetPixelDensity()` is output pixels per window unit (2 on a Retina display; both renderer backends follow the window's pixel size), `GetDisplayScale()` is the user's display scale. A headless `SDLMainWindow` answers 1, 1 and the whole window until set.

## Web build

The browser build (`ENGINE_TARGET_WEB`, presets `web-release` / `web-debug` and their `-single-thread` variants) uses this module with SDL3 built static (`ENGINE_STATIC_SDL`, the target `SDL3-shared` is an interface shim over `SDL3::SDL3-static`). It builds with emsdk 4.0.23 and runs in headless Chromium and Edge (`tools/web/tests/web_smoke.py`, `tools/web/CLAUDE.md`).

- **Threads.** The default web build is threaded: `cmake/BagiEngine.cmake` sets `SDL_PTHREADS=ON` and `-pthread` reaches SDL and SDL_image through `CMAKE_C_FLAGS`; the single-thread presets set it OFF. The `TaskManager`'s workers are Web Workers (`TaskSystem/CLAUDE.md`, "Browser"). A threaded page must be cross-origin isolated (`SharedArrayBuffer`): `serve.py` sends the COOP and COEP headers (`tools/web/CLAUDE.md`, "The page and the isolation").
- **Renderer.** The overlay names `WebGlRendererBackend` (`../WebGl/CLAUDE.md`). `SDLRendererBackend` (`opengles2`) serves a game whose overlay names it, and asks for vsync (`#ifdef __EMSCRIPTEN__`), else the loop runs on `setTimeout(0)`, not `requestAnimationFrame`. The overlay `web/config/` asks for `SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY`.
- **The page.** `web/shell.html` (`--shell-file`) has the `<canvas id="canvas">`; SDL looks for `#canvas`. The canvas is `100vw` x `100vh` by CSS.
- **Canvas size.** `SDLMainWindow::Initialize` adds `SDL_WINDOW_OPENGL` (else SDL's GLES2 renderer recreates the window and drops the page handlers), then calls `WebCanvas::Install(window)`, which sets the window to the inner size of the page (`FitWindowSize`: rounded, at least 64 units) at once and on every resize. `SDL_WINDOW_HIGH_PIXEL_DENSITY` makes the backing store `devicePixelRatio` times the window, which `GetPixelDensity()` reports.
- **Fullscreen of the page.** The shell asks for fullscreen on `document.documentElement` (`tools/web/CLAUDE.md`), not the canvas and not `SDL_SetWindowFullscreen`. SDL's `fullscreenchange` handler reports the desktop-mode size without resizing the canvas; ours runs after it and puts the page size back (not when the fullscreen element is a `CANVAS`); `orientationchange` fits too.
- **Safe area.** SDL's driver answers the whole window. `WebCanvas` reads `env(safe-area-inset-*)` through the padding of a hidden fixed element (`window.bagiSafeAreaProbe`; the shell's `viewport-fit=cover` makes the insets non-zero) at start and on resize, `fullscreenchange` and `orientationchange`; `GetSafeArea()` answers from the insets its `WebCanvas` kept. A change pushes `SDL_EVENT_WINDOW_SAFE_AREA_CHANGED`.
- **Input.** Fingers as in "Input and window metrics" (`IsDuplicateOfFinger`); the canvas has `touch-action: none`.
- **Text input.** SDL types a hardware keyboard and opens no on-screen one. Where the pointer is coarse `SDLWebTextInput` focuses a hidden `<input>` over the field, keeps what it types from SDL's window handlers and queues it for the provider (`RouteWebTextEvent`, pure); its listeners wake the loop. Platforms and limits: `.claude/rules/ui-text-field.md`.
- **Clipboard.** SDL has none on the web: `SDLClipboard.cpp` has `EM_ASM` glue over `navigator.clipboard` and the `paste` event (`BECore/Clipboard/CLAUDE.md`, "Browser").
- **Posting data.** `SDLWebPost` calls `window.bagiWebPost` (`web/shell.html`): `start` returns an id (0 = refused), `poll` -1 pending, 0 failed, else the HTTP status once; main thread only, the body read from a `HEAPU8.slice` (a view of shared memory is refused). Limits: `SDLWebPost.h`; server end: `serve.py` (`tools/web/CLAUDE.md`).
- **EM_ASM** code is stringized as written: keep it between `// clang-format off/on`.
- **Not checked:** the fullscreen, safe area and posting glue (compiled, not run), a real phone and its keyboard, a real GPU, Firefox and Safari.

## ImGui + SDL3

The backends are driven by events, not called from widgets: `ImGuiWidget` emits `ImGuiInitEvent`, `ImGuiNewFrameEvent` (before its `ImGui::NewFrame()`), `ImGuiRenderEvent` (after its `ImGui::Render()`) and `ImGuiShutdownEvent` of `RenderEvents`, and each renderer backend calls its ImGui backends in their handlers, so widget code stays backend-agnostic. The renderer that starts the SDL3 platform backend shuts it down too, after its own; the widget does it, with a warning, for one that does not.

## Error Handling

Log a failed texture load or create and fall back explicitly (skip the draw, a placeholder), never silently. Resolve asset paths through the `FileSystem`.
