# 3D: wet roads and polished floors reflect what stands on them

- Version: 1.74.0
- Entry: render-screen-reflections
- Date: 2026-12-26
- Bump: minor

## Added
- Screen-space reflections: `screenReflectionStrength` of `Camera3DComponent` (0, off, by default; needs a `tonemap`), with `screenReflectionMaxRoughness`, `screenReflectionMaxDistance` and `screenReflectionThickness`. Opaque meshes and models with the engine's surface material reflect by their roughness; terrain, skinned meshes, instance sets and own shaders show no reflections themselves. Guide: `docs/guide/screen-reflections.md`.
- `screenReflections` of a level in `config/RenderQualityConfig.xml`: `low` and `medium` turn the reflections off. An app with a `RenderQualityConfig.xml` of its own sets the attribute there.
- BagiDemo: a wet road with puddles and lamp posts in `--terrain`. BagiStress: the step `ssr` of `--stress-post`.
