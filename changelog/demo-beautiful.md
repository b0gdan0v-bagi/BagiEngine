# 3D: HDR and a post chain, metallic-roughness PBR, sky and image-based light; a BagiDemo showcase scene

- Version: 0.52.0
- Entry: demo-beautiful
- Date: 2026-12-16
- Bump: minor

## Added
- The 3D renderer draws into an HDR target and ends with a post chain (`PostSettings`: tonemapping, bloom,
  anti-aliasing, colour grading with a LUT, vignette). Adapt: nothing.
- `Material` has metallic-roughness PBR (`metallic`, `roughness`, metallic-roughness, occlusion and emissive
  maps, `emissive`), read from glTF models. Adapt: nothing.
- `EnvironmentComponent`: a sky from an HDR environment, image-based light baked from it (`EnvironmentBake`),
  intensity, yaw and height fog. Adapt: a 3D scene adds one to get a sky and ambient light.
- BagiDemo: a showcase scene, real spheres and capsules with textured terrain, and catalog scenes for local
  lights, 2D skeletons, sprite shaders and 3D models. Adapt: nothing.

## Breaking
- 3D lighting is PBR in linear HDR with tonemapping instead of Lambert straight to the screen, so an existing
  3D scene looks different (a material with defaults is a rough dielectric). Adapt: check a 3D scene by eye
  and set `metallic` / `roughness` and the post settings where it changed.
- `IGpuDevice` has `SupportsColorFormat` and `SetTargetTexture`, and `IRenderTarget` `GetColorFormat`, as pure
  virtuals. Adapt: only a backend of the game's own implements them.
