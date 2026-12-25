# 3D: textures can repeat or mirror, and stay sharp at a low angle

- Version: 1.42.0
- Entry: texture-repeat-anisotropy
- Date: 2026-12-25
- Bump: minor

## Added
- `wrapU` and `wrapV` (`Clamp`, `Repeat`, `Mirror`) of a texture in a `.material.xml`: a road, grass or a wall can be tiled. Without them a material's texture clamps as before. With a `spriteId` and in a sprite material they are ignored.
- Anisotropic filtering: `anisotropy` of `Camera3DComponent` (1 to 16, 1 is off) or `Scene3D::anisotropy`. The device and the quality level may allow less: `low` allows 1, `medium` 4.
- `IGpuDevice::SetTexture()` takes a `TextureSampling`, and `GetMaxAnisotropy()` says what the device can do.

## Changed
- Experimental: a `.glb` is drawn with the wrap modes of its own samplers, and a texture without a sampler repeats, as glTF says; before, every texture was clamped. Adapt: when a line of the opposite edge shows at the border of a leaf card or another cut-out, export the model with a sampler that clamps (`wrapS` and `wrapT` 33071).
- An app with its own `RenderQualityConfig.xml` limits the anisotropy only when the file names it. Adapt: add `anisotropy="1"` to `low` and `anisotropy="4"` to `medium` to get the engine's limits.
