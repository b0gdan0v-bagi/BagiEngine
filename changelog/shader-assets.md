# Shaders are content: a library of cooked shaders every backend reads

- Version: 0.47.0
- Entry: shader-assets
- Date: 2026-12-11
- Bump: minor

## Added
- `ShaderLibrary` and `ShaderCache`: a shader is a descriptor plus a Slang source compiled into every backend's form and cooked into a `.shaderbin`; Vulkan, SDL GPU and WebGl read the library, and a game ships a shader of its own without editing the engine.
- `shader_cook.py` and `--shader-dir` in the web and Android tools; `ENGINE_WEB_SHADER_DIR` and `ENGINE_ANDROID_SHADER_DIR` take shaders cooked on the host.

## Changed
- A web page and an Android bundle take cooked shaders; the tools that build them cook first, and the Slang sources stay out of the package.

## Breaking
- `be_compile_slang`, `be_translate_glsl_es`, `TextToHeader.cmake` and `BagiShaders.cmake` are gone: shaders are no longer compiled at build time. Adapt: describe the shader as a descriptor and cook it with the shader tools, set `ENGINE_WEB_SHADER_DIR` / `ENGINE_ANDROID_SHADER_DIR` for a web or Android build.
