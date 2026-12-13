# Physics: 3D queries, picking through colliders and a character controller

- Version: 0.49.12
- Entry: physics-queries-3d
- Date: 2026-12-13
- Bump: patch

## Added
- `PhysicsWorld3D` answers ray casts (`RayCast`, `RayCastAll`), shape casts (`ShapeCast`) and overlaps
  (`Overlap`) with a sphere, box or capsule, filtered by collider layers (`Physics/PhysicsQueries3D.h`).
- `CharacterControllerComponent` walks a node through the 3D world: slopes, steps, jumping, ground state
  and pushing of dynamic bodies. Sensors, contacts, queries, picking and the debug draw see it.
- `SceneSystem::VisitPickShapes` and `SceneSystem::FindPickShape` let a module offer 3D shapes to a pick.

## Changed
- A pick of a mesh or model node that has a solid 3D collider hits the collider's shape, not the boxes of
  the renderer. A node with a collider and no renderer is picked in the editor, and in a game only with
  its own `PointerTarget3DComponent`.
- `ScenePick::PickAt` (the editor viewport click and `scene_pick`) selects 3D nodes where no 2D candidate
  is under the point.
- `PhysicsContactSide::bodyNode` can be the node of a `CharacterControllerComponent`, which has no
  `RigidBodyComponent`.
