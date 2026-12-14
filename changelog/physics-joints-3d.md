# Physics: joints in the 3D world

- Version: 0.49.3
- Entry: physics-joints-3d
- Date: 2026-12-12
- Bump: patch

## Added
- The revolute, prismatic, distance and weld joint components work in a 3D scene as Jolt constraints, with limits, motors and springs; `collideConnected` and `content_validate` apply there too.
- A hanging jointed figure in the demo's 3D physics scene.

## Changed
- Joint content of a 3D scene, ignored before, now takes effect. A 3D hinge or slider with both motor and spring runs the motor only, with a warning; a 3D distance limit catches a body only after it passed the bound.
