# 3D: temporal anti-aliasing and motion vectors: thin things and leaves no longer shimmer in motion

- Version: 1.55.0
- Entry: render-temporal-aa
- Date: 2026-12-26
- Bump: minor

## Added
- `Camera3DComponent`: `taa` (off by default) and `taaSharpness`, temporal anti-aliasing for a camera with a tonemap; it costs nothing while off. `Camera3DComponent::CutHistory()` drops the history where an app teleports its camera.
- `config/RenderQualityConfig.xml`: `temporalAa` of a quality level; the engine's `low` draws none.
- Motion vectors of the camera, of moving and skinned meshes and of instances bent by the wind. An app with a `Scene3D` of its own names what moves by `MeshInstance::motionId` and the moment by `Scene3D::temporal.frame`.
- BagiStress: the step `taa` of `--stress-post`, a part of `all`, and the view `motion`.
