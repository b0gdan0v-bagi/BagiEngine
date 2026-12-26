# Live physics motion and turns in degrees for scripts

- Version: 1.22.0
- Entry: script-physics-motion
- Date: 2026-12-24
- Bump: minor

## Added
- `RigidBodyComponent`: `AddForce`, `AddImpulse` and `AddTorque` push a body at its centre of mass, in 2D and 3D. Scripts can call them, the velocity getters and setters, and `IsAwake`.
- `scene_get` of a simulated body shows its live velocity and whether it is awake.
- `bagi.turn`: turns in degrees from a script (`of`, `about`, `mul`). A `Quat` field takes a number of degrees or a vector of angles, in `scene_set` and `scene_put` too.
- A guide recipe: roll a ball.
