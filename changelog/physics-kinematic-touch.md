# Physics 3D: a touch with a sleeping kinematic body never ends

- Version: 1.85.7
- Entry: physics-kinematic-touch
- Date: 2026-12-27
- Bump: patch

## Changed
- 3D physics: a body that leaves a sleeping kinematic body (a platform at rest) now gets its `EndTouch`, and the next contact is a new `BeginTouch`; before, the touch stayed for ever.
- 3D physics: a touch that begins and is lost within one world step (several collision steps) now ends, at the next step.
