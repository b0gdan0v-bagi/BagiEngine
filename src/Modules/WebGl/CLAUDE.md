# WebGl Module

`WebGlModule` (`src/CoreWebGl/`, included as `<CoreWebGl/...>`) is the renderer backend of the browser, on **WebGL 2** (OpenGL ES 3.0). It exists in a web build only (`ENGINE_WITH_WEBGL`), so a desktop build and `ctest` compile none of it. Why WebGL 2 and not WebGPU: `.claude/rules/rendering-module.md`, "Generic GPU interface and 3D".

## Shaders

The build turns every shader of `ShaderIds`, ImGui's and the empty fragment shader into GLSL ES 3.00 and embeds the text (`CMakeLists.txt`; the binding names and the storage texture: `rendering-module.md`). `FindWebGlShader()` (`WebGlShaderTable.h`) gives the two stages of a `ShaderId` with its `ShaderInterface`; a shader that declares no fragment stage gets the empty one, since GL links no program without. ImGui's program has no `ShaderId`.

A new shader is a line in `CMakeLists.txt` and a row in `WebGlShaderTable.cpp`. A mistake in one shows only when the browser links the program.
