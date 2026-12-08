# WebGl Module

`WebGlModule` (`src/CoreWebGl/`, included as `<CoreWebGl/...>`) is the renderer backend of the browser, on **WebGL 2** (OpenGL ES 3.0). It exists in a web build only (`ENGINE_WITH_WEBGL`), so a desktop build and `ctest` compile none of it. Why WebGL 2 and not WebGPU: `.claude/rules/rendering-module.md`, "Generic GPU interface and 3D".

## `WebGlRendererBackend`

An `IRenderer` named by `renderer="WebGlRendererBackend"`. Its contract is the one of the SDL GPU backend (`../SdlGpu/CLAUDE.md`, "Life", "Window"), with these differences. It is tested by `BagiWebGlTests` in a browser (`.claude/rules/tests-module.md`, "GPU tests").

- **One context:** a page has one canvas, and a canvas hands a later context the very object of the one before, with the state it was left in. So a start sets every state the backend relies on, and `Destroy()` deletes every object it made. `InitializeOffscreen(width, height)` needs the canvas too, through a window of its own.
- **Back buffer:** a framebuffer of the backend's own (`SRGB8_ALPHA8`), so blending is linear as on the other GPU backends. The canvas has no sRGB form and starts its rows at the bottom: `Present()` draws the back buffer into it with a pass that encodes and turns it over.
- **Row 0 is the top** of every other framebuffer, as in an uploaded texture, because the shaders are built with Y turned over. So scissor, viewport, `readPixels` and sampling need no flip, and the front face is `GL_CW`.
- **Swap interval 1** keeps Emscripten's loop on `requestAnimationFrame`; 0 (`--uncapped`) moves it to a timer.
- The back buffer follows the window at `BeginFrame()`. Nothing sleeps for a hidden window: the thread is the page's.

## Resources

- **Release:** a resource keeps its GL names in a `WebGlOwnedHandles` member; the `WebGlObjects` of the backend deletes those of the live resources at `Destroy()`, from then on they read 0. `IsOwnedBy()` is how a resource of another backend, or of an earlier start, is refused: the context object is the same one after a restart, so its old names must not reach it.
- **Checked before GL:** a size past `GL_MAX_TEXTURE_SIZE` or without pixels is refused by the backend, since a GL error fails the test run. Nothing asks `glGetError()` after an allocation: it stalls the browser.
- **Textures** are `SRGB8_ALPHA8` (`RGBA8` for a data texture) with the levels of `MipChain`, sampled trilinear and clamped to the edge, as on the other GPU backends. Their native handle, like a target's ImGui id, is the GL name.
- **Files:** `WebGlTextureLoader` serves image files while this backend is the active renderer; a file it cannot make a texture of gives a failed one, which nothing draws or counts.
- **Targets** keep the contract of `../SdlGpu/CLAUDE.md`, "Targets": `SetRenderTarget()` clears at once with the colour of the last `Clear()`, else opaque black, and binds nothing between frames.

## Shaders

The build turns every shader of `ShaderIds`, ImGui's and the empty fragment shader into GLSL ES 3.00 and embeds the text (`CMakeLists.txt`; the binding names and the storage texture: `rendering-module.md`). `FindWebGlShader()` (`WebGlShaderTable.h`) gives the two stages of a `ShaderId` with its `ShaderInterface`; a shader that declares no fragment stage gets the empty one, since GL links no program without. ImGui's program has no `ShaderId`.

A new shader is a line in `CMakeLists.txt` and a row in `WebGlShaderTable.cpp`. A mistake in one shows only when the browser links the program.
