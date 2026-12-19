# Perf: frustum culling of static meshes still costs 0.07 ms per 5000 instances (stress-cubes work_ms +25..41 % against the baseline)

- Version: 0.57.3
- Entry: perf-culling-static-cost
- Date: 2026-12-19
- Bump: patch

## Added
- `Math/Aabb.h`: `CenterExtents`, `TransformCenterExtents()` and `AabbBlock` (8 boxes as center and half size); `Frustum` tests such a block at once. Adapt: nothing; `TransformBounds()` stays.

## Changed
- `Renderer3D` culls static meshes by world center and half size, 8 boxes at a time, in one walk for the camera and the light, and skips the light test when the shadow box holds the camera's view; the culling share of stress-cubes falls from 0.071 to 0.0255 ms. Profile zones mark the culling, batching and upload. Adapt: nothing.
