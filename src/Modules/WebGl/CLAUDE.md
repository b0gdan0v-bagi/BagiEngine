# WebGl Module

`WebGlModule` (`src/CoreWebGl/`, included as `<CoreWebGl/...>`) is the browser's renderer on **WebGL 2**, the fallback of the engine's web overlay where WebGPU cannot start, and the renderer of a phone, on **OpenGL ES 3.0** (the same API). It exists in a web and an Android build only (`ENGINE_WITH_WEBGL`), so a desktop build and `ctest` compile none of it. Why WebGL 2 stays beside WebGPU (`../WebGpu/CLAUDE.md`): `.claude/rules/rendering-module.md`, "Generic GPU interface and 3D".

## `WebGlRendererBackend`

An `IRenderer` named by `renderer="WebGlRendererBackend"`. Its contract is the one of the SDL GPU backend (`../SdlGpu/CLAUDE.md`, "Life", "Window"), with these differences. It is tested by `BagiWebGlTests` in a browser (`.claude/rules/tests-module.md`, "GPU tests").

- **One context:** a page has one canvas, and a canvas hands a later context the very object of the one before, with the state it was left in. So a start sets every state the backend relies on, and `Destroy()` deletes every object it made. `InitializeOffscreen(width, height)` needs the canvas too, through a window of its own.
- **Back buffer:** a framebuffer of the backend's own (`SRGB8_ALPHA8`), so blending is linear as on the other GPU backends. The canvas has no sRGB form and starts its rows at the bottom: `Present()` draws the back buffer into it with a pass that encodes and turns it over.
- **Row 0 is the top** of every other framebuffer, as in an uploaded texture, because the shaders are built with Y turned over. So scissor, viewport, `readPixels` and sampling need no flip, and the front face is `GL_CW`.
- **GPU time** (`WebGlFrameTimer`, a browser only): a `TIME_ELAPSED` query of `EXT_disjoint_timer_query_webgl2` from `BeginFrame()` to the end of the present pass, read in a later frame and given to `FrameStats::gpuMs`. Only one such query can be open in a context, so nothing else may time the GPU inside a frame. Times that the browser marks disjoint are dropped; without the extension `gpuMs` stays 0.
- **Swap interval 1** keeps Emscripten's loop on `requestAnimationFrame`; 0 (`--uncapped`) moves it to a timer.
- The back buffer follows the window at `BeginFrame()`. Nothing sleeps for a hidden window: the thread is the page's.
- **A lost context** (the browser takes it from a page, as under memory pressure) is not recovered from: no object is made again. `BeginFrame()` or a capture request finds it, from then on no frame is recorded and every capture, the pending one too, answers an error. It is asked before the back buffer follows the window, which a lost context cannot make. The page's shell tells the user to load it anew (`web/shell.html`).

## Android

The same code over the NDK's `libGLESv3` (the module links it; `__EMSCRIPTEN__` holds where a page and a phone differ, as in the lost-context check and the zeros `WebGlBuffer` uploads, which only a page's GL gives by itself), named by `mobile/config/ApplicationConfig.xml` with `SDLRendererBackend` as its `fallbackRenderer` for a phone without ES 3.0. The window needs `SDL_WINDOW_OPENGL`: SDL on Android makes the EGL surface only for a GL window. The window's surface, like the canvas, is not sRGB and has its row 0 at the bottom, so `Present()` is the same pass. **The EGL config:** the context takes the config of the window's surface (chosen by SDL's GL attributes at the window's creation), and after a pause SDL makes the surface again by the attributes of that time; a config that differs leaves every GL call without effect while EGL reports success (seen on the emulator: no texture name, a black screen), so `CreateContext()` resets the attributes after the context is made. SDL keeps the context over a pause (it unbinds it and binds it again); when it has to make a new one it makes it current with its default attributes and sends `SDL_EVENT_RENDER_DEVICE_RESET` (`mobile/CLAUDE.md`, "A lost GL context"). On `SDLEvents::RenderDeviceResetEvent` the backend:

- unbinds and destroys SDL's context first, so **no context is current** while the old objects go: a delete then reaches none, where in a new context an old name may be a live object (EGL ignores GL calls without a current context; seen on the emulator);
- sends `RenderEvents::DeviceResetEvent` (holders drop, `SceneSpatialSystem` its meshes, models and `Renderer3D`), clears the glyph atlases and the UI box textures, stops ImGui (ImGui asks for its textures again), lets go of the device and `WebGlObjects::Lose()`: every live resource reads zero names and stays owned;
- makes its own context (the attributes of `CreateContext()`, so a later pause keeps it), the back buffer, the present pass and a new device, reads each file texture of the resource cache into the same `WebGlTexture` and gives each render target new storage of its size; `DisownEmpty()` then refuses the rest (a texture made from pixels: its owner makes it again);
- starts ImGui again, carries on the frame the reset came in, and sends `RenderEvents::DeviceRestoredEvent`.

A context that cannot be made leaves the backend drawing nothing, logged, and answering every capture with an error, the pending one too, until a later reset sets one up; what the failed one refused stays refused. `--webgl-lose-context=N` (`LoseContextForCheck()`) destroys the context after N presented frames and queues the reset as SDL does; a debuggable APK takes it from `android_apk.py run --lose-gl-context`.

## 2D draws

As on SDL GPU (`../SdlGpu/CLAUDE.md`, "2D draws"): `SubmitBatch()` records the batch with `GpuPainter2D` through the backend's own device. GL has no pass object, so the 2D pass is only the backend remembering the output the draws are in. Whatever else draws (a pass of the device, the target calls, `Present()`) forgets it, and the next 2D draw sets the output up afresh: new code that draws outside the device calls `EndDrawPass()` first.

## ImGui

In a window the backend serves `RenderEvents::ImGui*Event`, with `ImGui_ImplSDL3` for the platform side and a renderer of its own (`WebGlImGuiRenderer`) for the draw data, since the vendored ImGui has no OpenGL backend and nothing is added to it. It draws into the back buffer with the program of `ImGui.slang`, which makes the vertex colours linear as on SDL GPU. What it does alike with the WebGPU one is in `../SDL/CLAUDE.md`, "ImGui + SDL3".

- **Textures:** ImGui asks for them as it goes (`ImGuiBackendFlags_RendererHasTextures`); they are `RGBA8`, whose texels are taken as they are. What `ImGui::Image` shows is the GL name of an engine texture or target.
- GL ES 3.0 adds no vertex offset at a draw: that of a command goes into the attribute pointers, as in the device. A command with texture 0 draws nothing.
- A page has no windows outside its canvas, so ImGui is given no platform windows.
- `Destroy()` stops the renderer first, when nothing else has.

## `WebGlDevice`

Its contract is that of the other devices (`../SdlGpu/CLAUDE.md`, "`SdlGpuDevice`"). A recorded call is a GL call made at once, so every rule is checked before GL: an error of GL is read by nobody and fails the browser test run. The rules of the recording calls are `GpuPassRecorder`'s (`BECore/Renderer/Gpu/`); the device adds what needs a GL object.

- A draw binds again all it reads (framebuffer, program, vertex pointers, index buffer, textures), since a resource made in the middle of a pass moves GL's bindings. Blend, cull and depth state are set at `SetPipeline()`: making a resource leaves them.
- GL ES 3.0 adds no vertex offset at a draw, so it goes into the attribute pointers; a draw whose offset starts before the vertex data is dropped, the one rule of a draw the device has of its own.
- A caller's buffer is held while bound: GL has no deferred release, and a deleted buffer is none for the next draw.
- WebGL 2 always restarts the primitive at the largest index of a type, so 16-bit indices name vertices up to 65534.
- A viewport is rounded to whole pixels.
- **Texture sampling:** a texture keeps the parameters of the default sampling; a binding with another one puts a sampler object over its unit, made at its first use and kept by the device. A sampler object overrides the parameters of whatever texture the unit holds, so it is unbound when the slot takes the default, a depth or target texture, and at the end of the pass: ImGui and the present rely on their textures' own (the storage texture's unit never takes one). Anisotropy is `EXT_texture_filter_anisotropic`, asked at every context as the other extensions are (the device, and so its samplers, is made anew with the context); without it the limit is 1.
- **Frame geometry** (`WebGlFrameGeometry`): a vertex and an index buffer per frame, two pairs taken in turn.
- A depth texture is attached to the output's framebuffer for the length of a pass, which holds it; a depth-only pass has a framebuffer of the device without a colour attachment (draw buffer `NONE`).
- A sampled depth texture (or target) is unbound when its pass ends: left in a unit, it would make a later pass into it a feedback loop.
- **Instances:** GL ES 3.0 has no base instance either, so the first one is part of the attribute pointers. The blocks of a frame share a buffer in `WebGlFrameGeometry`; one that is outgrown stays until the next frame, since a block handed out still names it.
- **Frame storage** (`WebGlFrameStorage`): GL ES 3.0 has no storage buffers, so a block is an `RGBA32F` texture of its own, `kWebGlStorageRowTexels` to a row, sampled nearest (a float texture with a linear filter reads as zeros). It takes the unit behind the texture slots (`kWebGlStorageUnit`). A block of more rows than the longest texture side is refused.

## Resources

- **Release:** a resource keeps its GL names in a `WebGlOwnedHandles` member; the `WebGlObjects` of the backend deletes those of the live resources at `Destroy()`, from then on they read 0. `IsOwnedBy()` is how a resource of another backend, or of an earlier start, is refused: the context object is the same one after a restart, so its old names must not reach it. The rules of ownership are `GpuOwned.h`'s (`BECore/Renderer/Gpu/`); the module gives the release and what a lost context does to the names.
- **Checked before GL:** a size past `GL_MAX_TEXTURE_SIZE` or without pixels is refused by the backend, since a GL error fails the test run. Nothing asks `glGetError()` after an allocation: it stalls the browser.
- **Textures** are `SRGB8_ALPHA8` (`RGBA8` for a data texture) with the levels of `MipChain`, made to be sampled trilinear and clamped to the edge, as on the other GPU backends (another sampling is a binding's, "`WebGlDevice`"). Their native handle, like a target's ImGui id, is the GL name.
- **Half-float textures:** `CreateHdrTexture()` makes a `GL_RGBA16F` texture of the levels as given (`GL_HALF_FLOAT` texels, one `glTexSubImage2D` per level; trilinear, clamp). WebGL 2 filters it linearly without an extension. A context the browser takes does not bring it back: it holds no source to remake it from, like a data texture.
- **Cooked blocks:** the file loader asks for the blocks of a cooked file in the format the context samples (`GetSampledBlockFormat()`), else for RGBA8. Each context, a remade one too, is asked anew: in a page a format is an extension that is off until turned on, and on OpenGL ES only ETC2 is certain. `CreateFileTexture()` refuses blocks of a format that is not on, which GL would answer with an error. A page has no encoder, so the tests draw the cooked pictures of `tests/WebGl/CookedSample/`.
- **Files:** `WebGlTextureLoader` serves image files while this backend is the active renderer; a file it cannot make a texture of gives a failed one, which nothing draws or counts.
- **Targets** keep the contract of `../SdlGpu/CLAUDE.md`, "Targets": `SetRenderTarget()` clears at once with the colour of the last `Clear()`, else opaque black, and binds nothing between frames. The rules of the target, clear and capture calls are `GpuOutputState`'s (`BECore/Renderer/Gpu/`), as on the other GPU backends.
- **Colour formats:** `ColorFormat::Rgba16Float` is a `GL_RGBA16F` target and needs `EXT_color_buffer_float`, which a page has to turn on and OpenGL ES 3.0 may lack: `EnableWebGlFloatTargets()` asks at every context (a remade one too), and without it `SupportsColorFormat()` is false, `CreateColorTarget()` null and `CreatePipeline()` refuses the format. GL has no format in a pipeline, so the program is the same for both and the shaders write linear, which the sRGB target encodes and a float one keeps; `SetPipeline()` still compares the description's format with the pass target's. `SetTargetTexture()` binds a written target of another pass through a unit like a depth texture, and `EndPass()` unbinds it so that a later pass into it is no feedback loop. A float target is no `SetRenderTarget()` target (dropped, logged: the 2D pipelines are the back buffer's format) and has no ImGui id; `GetOutputClearColor()` keeps the colours as given beside the linear ones.

## Shaders

The module has no shader of its own: it reads the `GlslEs` blobs of the `ShaderLibrary` (`BECore/Renderer/Shader/CLAUDE.md`), which a desktop cook wrote as `.shaderbin` and a page or a phone loads. A page has no `slangc` and no `spirv-cross`, so a descriptor with no cooked file is one `LOG_ERROR` and no pipeline: the one place that says "cook" is `FindGlslEsProgram`, and `WebGlPipeline::Create` refuses with the shader named. A new shader is a descriptor (`config/shaders/`), never a line here; the binding names, the storage texture and the `Draw` block that its source keeps are in `rendering-module.md`.

`FindWebGlShader()` (`WebGlShaderTable.h`) is `FindGlslEsProgram` of the library: the `ShaderInterface` and the two stage texts as views into the blobs, with the fragment text of `EmptyFragment` for a depth-only shader. The text has no terminator, so `LinkWebGlProgram` passes the length to `glShaderSource`. ImGui's program is the shader `ImGui` of the library (`GetWebGlImGuiShaderSources()`); the present pass keeps its two literal sources, which no shader of the library describes. `kWebGlStorageRowTexels` is `ShaderFormArguments::kWebGlStorageRowTexels`, the width the descriptors' `webGlDefines` and `WebGlFrameStorage` agree on. A mistake in a translated shader shows only when the browser links the program (`WebGlShaderTest`).
