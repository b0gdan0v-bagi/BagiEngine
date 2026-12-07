# 2D physics in a scene: a world, rigid bodies and colliders as components

- Version: 0.39.0
- Entry: physics-world-2d
- Date: 2026-12-07
- Bump: minor

## Added
- `PhysicsWorld2DComponent` enables a scene's physics world (`PhysicsWorld2D`, a scene system: gravity, units per meter, sub-steps, threads from `physicsThreads` of the application config); `RigidBodyComponent` (static, kinematic, dynamic) and the colliders `BoxColliderComponent`, `SphereColliderComponent`, `CapsuleColliderComponent`, `Polygon2DColliderComponent` and `Chain2DColliderComponent`, with layers by name. Bodies write their transforms back after a step; a setter, tween, drag or undo of a transform is taken as a write from outside without a hook. The step is deterministic at 1 and 8 threads and allocates nothing in a steady frame. Adapt: nothing; a game adds the components to a scene to get physics (`src/Modules/Physics/CLAUDE.md`).
- Scene hooks for a subsystem outside BECore: `SceneSystem`, `ComponentProblems` (what `content_validate` and the log say about a component), `Scene::GetMoveCount()`. Adapt: nothing.

## Breaking
- `physics` is a built-in editor category. Adapt: rename the game's own category `physics`, if it has one.
- Every web page needs WebAssembly SIMD (Chrome 91, Firefox 89, Safari 16.4), threaded or not: Box2D is in every page and its solver is SIMD; an older browser fails to compile the `.wasm`. Adapt: nothing in code; say so where the game's page lists the browsers it supports.
