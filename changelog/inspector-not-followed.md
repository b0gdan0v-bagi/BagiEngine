# A value written in the inspector takes effect at once on boards, skeletons, click targets, particles and physics

- Version: 1.87.6
- Entry: inspector-not-followed
- Date: 2026-12-27
- Bump: patch

## Changed
- Editor: a field of a board, a zone, an item face or its gestures, of a skeleton and of a 3D click target written in the inspector takes effect at once instead of at the next load.
- Particles: turning `looping` off ends the emission of an emitter that plays, as `Stop()` does.
- Physics: a change of the gravity of the world wakes the sleeping dynamic bodies, in 2D and 3D.
- Physics 3D: `fixedRotation` switched on stops the spin the body had, and the damping of a static body can be written while the simulation runs.
