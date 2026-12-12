# 3D: frustum culling and levels of detail

- Version: 0.49.0
- Entry: frustum-culling
- Date: 2026-12-12
- Bump: minor

## Added
- `BECore/Math`: `Aabb`, `TransformBounds` and `Frustum`; `Mesh::GetBounds` (static and skinned) and `WorldBounds(MeshInstance)`.
- Levels of detail from glTF `MSFT_lod`: a model renderer draws the level its size on screen asks for and nothing below the last size.
- `culledInstances` and `culledShadowInstances` in the draw counters, `frame_stats` and the profiler overlay.
- BagiStress: `--stress-world` for `cubes`, `--stress-no-culling`, `--stress-lod`.

## Changed
- `Renderer3D` leaves out of the picture and of the shadow map the instances outside the view or the light's box; `SetCullingEnabled(false)` draws all of them.
- A lower level of an `MSFT_lod` node is no longer drawn, picked or collided with on its own.

## Breaking
- `ModelJointBounds` is now `JointBounds` in `Renderer/Render3D/JointBounds.h`. Adapt: rename the type and include the new header.
