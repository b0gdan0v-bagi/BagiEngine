# Scripts: 3D ray casts, shape casts and overlaps, and the jump and ground of a character

- Version: 1.50.0
- Entry: script-physics-3d
- Date: 2026-12-26
- Bump: minor

## Added
- A script gets the 3D physics of its scene with `self:sceneSystem("PhysicsWorld3D")` and calls `RayCast`, `RayCastAll`, `ShapeCast` and `Overlap`.
- `CharacterControllerComponent` gives scripts `Jump`, `GetVelocity`, `GetGroundState`, `GetGroundNormal` and `GetGroundNode`.
- The script guide has recipes of a third-person hero: the queries, the walk and the camera.

## Changed
- Experimental: `PhysicsQueryShape`, `PhysicsQueryFilter` and `PhysicsQueryHit` are reflected and no longer aggregates. Adapt: set the members one by one instead of with designated initializers.
- Experimental: `PhysicsQueryFilter::layers` owns its names instead of viewing them, and the queries take the filter as an `Optional`. Adapt: fill `layers` with `push_back`.
