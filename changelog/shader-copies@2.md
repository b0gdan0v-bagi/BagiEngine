# The three single-draw 3D shaders are gone

- Version: 1.92.11
- Entry: shader-copies
- Merge: 2
- Date: 2026-12-29
- Bump: patch

## Changed
- Experimental: the shaders `Lit3D`, `Lit3DShadowed` and `ShadowDepth3D` are removed, with `ShaderIds::lit3D`, `lit3DShadowed` and `shadowDepth3D`. `Renderer3D` drew with none of them, so its picture does not change. Adapt: use `lit3DInstanced`, `lit3DShadowedInstanced` and `shadowDepth3DInstanced`. They read an `InstanceData` per instance and shade with the metallic-roughness model; for plain Lambert light write a `.shader` of your own.
- Experimental: `Renderer3D::MakeLitPipelineDesc()`, `MakeShadowedLitPipelineDesc()` and `MakeShadowDepthPipelineDesc()` are removed. Adapt: use `MakeInstancedLitPipelineDesc()`, `MakeInstancedShadowedLitPipelineDesc()` and `MakeInstancedShadowDepthPipelineDesc()`.
- Experimental: `Renderer3D::MakeDrawConstants()` and the C++ struct `DrawConstants` are removed. Adapt: fill an `InstanceData`; a shader of your own with a `Draw` block has a struct of its own.
- Experimental: `Lit3D.slang` and `ShadowDepth3D.slang` compile only with `INSTANCED` defined. Adapt: add the define to a `.shader` that names one of them.
