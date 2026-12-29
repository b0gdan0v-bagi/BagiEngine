# SDL Module Guidelines

## Overview

SDL3: window, input events and the SDL renderer backend. `Vulkan` is the alternative backend; both implement `BECore/Renderer` (`.claude/rules/rendering-module.md`). `IMainWindow`, `MainWindowManager` and `MainWindowAccessor` live in `BECore/MainWindow/`, not here.

The web (Emscripten) has no Vulkan: its window config and renderer come from the content overlay `web/config/` ("Web build").

## Components

- **`CreateSdlApplication`** (`SDLApplication.h`, what `type="SDL3ApplicationFabric"` of `ApplicationConfig.xml` starts; any other value goes to the deprecated `ApplicationFabric`) creates the window from the config file that `path` names (an empty `path` is a logged error), the renderer that `renderer` names and the events provider. The renderer is `SDLRendererBackend` when `renderer` is empty or the run is headless; `options.backend` overrides the name. `fallbackRenderer` draws when the named one fails to start or no backend registers its name (a warning; without a usable fallback, a logged error and no start), never in a headless run or for `--backend`. The window is made first, so its flags follow the renderer the config names (`SDLUtils::WindowBackendFor`); one that fails with the Vulkan flag is made again without it (not for `--backend=vulkan`).
- **`SDLFrameWaiter`** is the main loop's `IFrameWaiter` (`BECore/Time/CLAUDE.md`, "The loop"), attached by `SDLEventsProvider`. It flushes the poll sentinel an SDL wait leaves, at which the next `SDL_PollEvent` loop would stop before the input.
- **`ImageFile.h`** decodes to straight RGBA (`DecodePngOrJpegImage()` for a model's picture). **A side limit holds before a decoder allocates**, so `ReadImageFile` takes only the formats whose sides it can read first. **PNG goes through `stb_image`, as Apple's SDL_image premultiplies alpha.**
- **`TextureLoading.h`** is the shared part of the backends' texture loaders (the choice by active renderer, the block format asked, the answer of a failed load); a backend keeps a registered loader class with its upload.
- **`SDLWindowConfig`:** the editor's mirror of it and why it has no cooker: `BECore/Cook/CLAUDE.md`, "Editable configs".

**Rules:** forward declare SDL types in headers. Only `SDLEventsProvider` polls SDL events; engine-facing code uses `IRenderer` / `ITexture`, never raw SDL handles.

## Headless and screenshots

`--headless` (`ApplicationOptions::headless`; `Control/CLAUDE.md`) runs an app with no window at all:

- `SDLMainWindow` sets `SDL_HINT_VIDEO_DRIVER` to `dummy` before `SDL_Init` (reset on `Destroy()`) and takes `SDL_WINDOW_VULKAN` out of the flags. Its size is the configured one, or that of `--window` / `--density` / `set_window` (`.claude/rules/control-window-api.md`).
- `CreateSdlApplication` ignores `renderer` and creates `SDLRendererBackend`, which asks SDL for the `software` renderer. The texture loader follows the renderer.
- The `dummy` driver with the software renderer works on macOS and Windows 11, the Editor run mode included (`--headless --editor`); a hidden `cocoa` window with it does not (`software not available`), and `offscreen` needs OpenGL.
- There is no vsync (`SDLRendererBackend` asks for it only on a window with a display, and not on a hidden one), so on the real clock it draws as fast as it can: use `--manual-clock`.

**`--hidden-window`** shows no window on the screen but uses a real GPU: a borderless, unfocusable utility window moved off every display and then shown, because one left hidden is vsync-paced, which an "uncapped" benchmark would measure. On macOS the run is also a background app (`SDL_HINT_MAC_BACKGROUND_APP`). The display may sleep: SDL starts with `SDL_HINT_VIDEO_ALLOW_SCREENSAVER` and `SDLDeviceBackend` ignores a wish to keep the screen on, which `Device` has by default. `IMainWindow::IsHidden()` is true and `IsHeadless()` false. The output is the config's size in pixels on every display (`SDLUtils::ApplyStartOptions`, which also drops full screen and minimized for a hidden and a headless window), and `CreateSdlApplication` calls `IRenderer::SetUncapped(true)`. It makes no sound, like a headless run (`ApplicationOptions::IsUnseen()`).

`--backend=` picks the renderer: `sdl-gpu` (refuses a software renderer), `vulkan`, `software` (the headless one). A backend that was asked for and cannot start logs `Backend '<name>' is not available on this machine: <reason>` and fails the start-up; `tools/perf/stress_frames.py` and `BACKEND_UNAVAILABLE_MARKER` in `tools/control/app_process.py` match that text to skip.

**A skipped picture** (`IRenderer::SetPictureSkipped()`): for that frame the backend drops the calls that put pixels into the back buffer and does not present. Everything before SDL runs as ever (batching, counters, texture state) and render targets are drawn, since one may be drawn once and read later. **The draw pass itself is never skipped:** canvas layout, transitions, scroll inertia, the view fit and the glyph atlases live in `OnDraw()` and `Scene::Draw()`. A capture asked before the first dropped draw turns the frame back on, a later one, or one asked while a render target is bound, is served by the next frame.

Pixels leave a renderer through `IRenderer::RequestCapture()` / `RequestTargetCapture()` (contract: `IRenderer.h`). `SDLRendererBackend` serves them in `PresentFrame()` just before `SDL_RenderPresent`, after which the back buffer is undefined. The `screenshot` method of the control API: `SDLScreenshot.h`, which waits (`DeferUntilCaptured()`) for a backend that answers a capture frames later.

## Batching

`SDLRendererBackend` turns the `IRenderer` batcher on (`.claude/rules/rendering-module.md`, "Batching", with what flushes it): `SubmitBatch()` is one `SDL_RenderGeometryRaw` (but see "Mip levels") over scratch arrays kept between calls. No `SDL_Renderer` driver draws a sprite material: the sprite is drawn plain.

**The software renderer batches only what `SDLBatchCaptureTest` proved byte-equal** (`SetBatchOnlyExactDraws`): a whole-pixel rect with positive size that is opaque, additive or multiplied, and `DrawTransformedRect()`. Drawn at once, because the images differ: a fractional edge, a translucent straight-alpha rect (the triangle blend rounds differently from `SDL_BlendFillRects`), a rect without extent, every textured quad and `DrawGeometry()`.

## Mip levels

`SDL_Renderer` has no mipmaps, so `SDLTexture` keeps each level of its `MipChain` as a texture of its own (level 0 is the handle ImGui gets). A draw takes the nearest level (`MipChain::ChooseLevel`), bilinear, no blend between levels. A quad chooses by its more shrunk axis; `DrawGeometry` and a batch choose per triangle, one `SDL_RenderGeometryRaw` per run of equal level, in order. The software renderer cuts a level's source rect to whole texels. Render targets have no levels. **Every set of a blend mode or a modulation on a level goes through `SDLMipTextures::ApplyState()` / `ApplyBlend()`**, which call SDL only on a change; a setter elsewhere makes the record lie. A draw that leaves alpha puts the level back once queued (SDL has captured the mode), because ImGui draws the shared handle as it finds it.

## Render targets

`SetRenderTarget()` and `UnsetRenderTarget()` flush the open batch (it belongs to the target it was drawn for); the clear colours: `.claude/rules/rendering-module.md`, "`BeginFrame(color)` and `Clear(color)`". `PresentFrame()` unsets a target left open first: the window is what is presented and captured, so an editor screenshot is the whole window. SDL keeps the clip per target.

## The software present allocates per rotated sprite

`SDL_RenderPresent` of the software renderer allocates **for every rotated sprite in every frame** (`COPY_EX`: `SW_RenderCopyEx` makes up to three surfaces); a sprite with no rotation and no flip is a plain blit. **Nothing cheap on the engine's side:** a flip allocates in `COPY_EX` too and `DrawGeometry` is wrong for a turned texture here (`.claude/rules/rendering-module.md`, "Software rasterizer").

## Input and window metrics

`SDLEventsProvider::ConvertSDLEvent` emits each SDL event raw as `SDLEventWrapper` (ImGui reads those), then converts it into `SDLEvents` (`Events/SDLEvents.h`):

- **Capture by ImGui:** mouse and finger events are kept back while an ImGui context exists and `WantCaptureMouse`, key and text events while `WantCaptureKeyboard`.
- **Mouse and fingers** go through `UIInput` (`BECore/Input/CLAUDE.md`, which has its rules and "Pointers and touch"): it is the one door for mouse input, of the provider and of `ViewportWidget`, and only an event nobody consumed is emitted for app code.
- **Cursor capture** (`BECore/Input/CLAUDE.md`, "Cursor capture"): the provider applies `CursorCapture` to the focused window, tells it of the focus and feeds `InputMap` the raw `xrel` / `yrel`, in window units. A web page has no code of its own: SDL's Emscripten driver asks for the pointer lock and takes it again on a click. Not checked: a real browser, and the mode of a real window (a test has no focused one).
- **Keys and text:** keys go through `InputMap::DispatchKeyDown` / `DispatchKeyUp` (`BECore/Input/CLAUDE.md`, "Input actions"), which emit the raw events; no `KeyDownEvent` while a field has the text focus; Cmd+V (Apple) / Ctrl+V (else) also calls `Clipboard::RequestPaste()`. Text goes to the text focus, else to `TextInputEvent`, and only while text input is on (`StartTextInput`: no autocorrect, no capitals).
- **Gamepads:** the provider starts `SDL_INIT_GAMEPAD` for a window on a screen only, so a headless run and a test open no device while pushed events are still handled; a failure is a warning. It opens a pad on `GAMEPAD_ADDED` and closes it on `REMOVED`, releasing what it held, and feeds `InputMap` alone: there is no raw gamepad event for app code. The editor's ImGui opens the pads too (its gamepad navigation).
- **Window:** a close of the main window also emits `QuitEvent`. `SafeAreaChangedEvent` has no payload: read `IMainWindow::GetSafeArea()`.
- **Device and app:** a render reset emits the raw `RenderDeviceResetEvent`, then the backend's `DeviceResetEvent` and `DeviceRestoredEvent`. App events and `SDLK_AC_BACK` go to `AppLifecycle` (`mobile/CLAUDE.md`).

**Mouse positions are in output pixels**, not scene units (`Scene::ScreenToSceneX/Y` maps them): SDL reports window units, and the provider multiplies positions and relative motion by `IMainWindow::GetPixelDensity()` before `UIInput` sees them, read per event because a window can move to another display. The raw `SDLEventWrapper` that ImGui reads stays in window units (ImGui scales itself), as does the viewport-local position of `ViewportWidget`.

**While the app is paused or the scenes are edited** (`PlaySession::DropsGameInput()`; the manual clock is a pause) the provider drops the app-bound mouse (so `UIInput` sees nothing), key and text events (a focused field's too): dropped, not queued, so such a click never fires later. A release is dropped like the rest; the press it ends, when the provider dispatched it, is cancelled (`UIInput::CancelPress`), and `InputMap` still gets every release of a key, a button and a finger. Kept: the raw `SDLEventWrapper` (ImGui, `Ctrl+Shift+E` and `Ctrl+Shift+P` read it), `QuitEvent` and the window, safe-area and orientation events. `UIInput` itself is not gated: input injected by the control API (`ui_click`, `click_at`) still works. `ViewportWidget::ForwardMouse` drops too and forgets a press begun before.

**Window metrics** (`IMainWindow`): `GetWidth()` / `GetHeight()` and `GetSafeArea()` are in window units, `GetPixelDensity()` is output pixels per window unit (2 on a Retina display; both renderer backends follow the window's pixel size), `GetDisplayScale()` is the user's display scale. A real window's values are read live and fall back to the config's size or the neutral values of `IMainWindow` when SDL cannot tell. A headless `SDLMainWindow` answers a display scale of 1, and a density of 1 and the whole window as the safe area until set.

## Web build

The browser build (`ENGINE_TARGET_WEB`, presets `web-release` / `web-debug` and their `-single-thread` variants) uses this module with SDL3 built static (`ENGINE_STATIC_SDL`, the target `SDL3-shared` is an interface shim over `SDL3::SDL3-static`). It runs in headless Chromium and Edge (`tools/web/CLAUDE.md`).

- **Threads.** The default web build is threaded (`TaskSystem/CLAUDE.md`, "Browser"), so the page must be cross-origin isolated (`tools/web/CLAUDE.md`, "The page and the isolation").
- **Renderer.** The overlay names `WebGpuRendererBackend` (`../WebGpu/CLAUDE.md`) with `WebGlRendererBackend` (`../WebGl/CLAUDE.md`) as its fallback. `SDLRendererBackend` (`opengles2`) serves an app whose overlay names it, and asks for vsync, else the loop runs on `setTimeout(0)`, not `requestAnimationFrame`.
- **Canvas size.** `SDLMainWindow` adds `SDL_WINDOW_OPENGL`, else SDL's GLES2 renderer recreates the window and drops the page handlers; `WebCanvas` then keeps the window at the size of the page. SDL looks for `#canvas`; the shell's canvas has `touch-action: none`.
- **Fullscreen of the page.** The shell asks for fullscreen on `document.documentElement`, not the canvas and not `SDL_SetWindowFullscreen`. SDL's `fullscreenchange` handler reports the desktop-mode size without resizing the canvas; ours runs after it and puts the page size back (not when the fullscreen element is a `CANVAS`).
- **Safe area.** SDL's driver answers the whole window, so `WebCanvas` reads `env(safe-area-inset-*)` of the page (the shell's `viewport-fit=cover` makes them non-zero).
- **Text input.** SDL types a hardware keyboard and opens no on-screen one. Where the pointer is coarse `SDLWebTextInput` focuses a hidden `<input>` over the field, keeps what it types from SDL's window handlers and queues it for a sink (the app's field or an editor field); its listeners wake the loop. Platforms and limits: `.claude/rules/ui-text-field.md`.
- **Posting data.** `SDLWebPost` calls `window.bagiWebPost` (`web/shell.html`): `start` returns an id (0 = refused), `poll` -1 pending, 0 failed, else the HTTP status once. The body, a text or bytes (`WebPostStartBytes`), is read from a `HEAPU8.slice` copy (a view of shared memory is refused; `SDLWebDownload` copies for the same reason). Limits: `SDLWebPost.h`.
- **A hidden tab** (`SDL_EVENT_WINDOW_HIDDEN` / `SHOWN`, taken in the event watch: the queue is not read once the tab is hidden) is the background for `Telemetry` only; `AppLifecycle` and the sound are not told.
- **EM_ASM** code is stringized as written: keep it between `// clang-format off/on`.
- **Not checked:** the fullscreen, safe area and keyboard glue (compiled, not run), a real phone, a real GPU, Firefox and Safari.

## ImGui + SDL3

The backends are driven by events, not called from widgets: each renderer backend calls its ImGui backends in the handlers of the `ImGui*Event`s of `RenderEvents`, which `ImGuiWidget` emits, so widget code stays backend-agnostic. The renderer that starts the SDL3 platform backend shuts it down too, after its own; the widget does it, with a warning, for one that does not.

The backends ImGui ships no renderer for (WebGL, WebGPU) write their own, and share through `CoreSDL/ImGuiDrawData.h` what has to stay the same in both: the constants of `ImGui.slang`, what they tell the context, and the scissor of a command (`ImGuiScissor`: every pixel the clip touches, as `ScissorInTarget()` cuts any scissor).
