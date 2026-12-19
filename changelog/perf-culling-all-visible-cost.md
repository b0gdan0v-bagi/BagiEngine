# Perf: 3D culling still costs ~0.035 ms a frame when every instance is visible (stress-cubes-sdl-gpu-api work_ms +14 % against the baseline)

- Version: 0.58.1
- Entry: perf-culling-all-visible-cost
- Date: 2026-12-19
- Bump: patch

## Added
- `Frustum::Contains(const Aabb&)` (false for a box with a NaN or infinite end), `CenterExtentsOf(Aabb)` and `TransformCenterExtents(Mat4, CenterExtents)` in `Math/`. Adapt: nothing.

## Changed
- `Renderer3D` culls a chunk of 64 instances that the camera and the light hold whole without testing each one, looks the local box of a static mesh up once per run of equal meshes, and `InstanceBatches::Build` takes an unfiltered path when nothing is culled: on stress-cubes (5000 visible cubes) the draw pass falls from 0.124 to 0.105 ms; what is drawn and counted is unchanged. Adapt: nothing.
