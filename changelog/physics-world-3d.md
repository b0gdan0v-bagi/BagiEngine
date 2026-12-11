# Physics: a 3D world over Jolt, on the same body and collider components

- Version: 0.47.1
- Entry: physics-world-3d
- Date: 2026-12-11
- Bump: patch

## Added
- `PhysicsWorld3DComponent` and the 3D physics system over Jolt: a scene picks a 2D or a 3D world, and `RigidBodyComponent` and the collider components drive either.
- 3D colliders: sphere, box, capsule, and a convex hull or a static mesh from a model (`ModelColliderComponent`), with layers and masks, sensors, contacts and hit events through the same events as 2D, pause, step and the world report.
- `StressPhysics3D` (flags `--stress-physics-shape`, `--stress-physics-floor`) and `DemoPhysics3D` scenes, the 3D determinism reference and a guide page on physics.

## Changed
- A 3D shape in a 2D scene (or the other way round) is a finding of the scene check instead of being ignored.
