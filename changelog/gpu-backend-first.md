# No backend implements IGpuDevice: no 3D pixel reaches the screen (the first GPU backend, the Slang build step, a lit cube)

- Version: 0.31.29
- Entry: gpu-backend-first
- Date: 2026-11-30
- Bump: patch

## Added
- The Vulkan backend implements `IGpuDevice` (`Vulkan/src/CoreVulkan/Gpu/`): buffers, textures, depth, pipelines, render passes on render targets and a uniform ring; a frame draws 3D first and the 2D renderer over it on the back buffer, and a capture of the window works on Vulkan. `BagiStress` has a lit textured cube scene. Adapt: nothing.
- A shader shared by backends is a `.slang` file of `BECore/Renderer/Render3D/Shaders/`, compiled to SPIR-V at build time by `compile_slang_shader` and embedded in a header (`.claude/rules/cmake-rules.md`, "Shaders"); the first is `Lit3D` (`ShaderIds::lit3D`). Adapt: nothing.

## Changed
- A build with `ENGINE_WITH_VULKAN` needs `slangc` beside `glslc` (from `VULKAN_SDK`, else `PATH`). Adapt: a machine that builds a game with Vulkan installs a Vulkan SDK that has `slangc`.
