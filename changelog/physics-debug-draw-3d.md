# Physics: 3D colliders and contacts are drawn by the debug draw (slice 1 of 2)

- Version: 0.49.1
- Entry: physics-debug-draw-3d
- Date: 2026-12-12
- Bump: patch

## Added
- `PhysicsDebugDraw` in a 3D scene: wireframes of the colliders (also before the world is built), bounding boxes and contact points with normals, projected through the scene's camera, on every renderer. Joints are not drawn yet.

## Changed
- A 3D scene no longer gets the outlines of the 2D world under the debug draw.
