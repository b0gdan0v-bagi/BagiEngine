# Ropes of the 3D world

## Why an own chain

A rope is the engine's own particle chain that asks Jolt's queries what is in its way; it is neither a Jolt soft body nor a chain of rigid bodies. A soft body is a body of the world, which queries, sensors, characters, the write-back and the layers of each collider would all have to leave out, and it collides by its vertices only.

## The solver (`RopeSolver3D`)

Particles of one mass in **metres** and seconds, stepped by XPBD in `kSubsteps` substeps; no scene, component or service. A substep: integrate (the damping takes speed, gravity adds it), the pinned particles go a share of the way to their targets, bending, lengths, the collider.

- **Lengths do not give.** The equations of all segments are solved together (a chain makes them tridiagonal), so a long chain stretches no more than a short one. The one exception is asked for: two pins farther apart than the chain between them make its segments longer, all in the same proportion.
- A pin holds its particle against everything, the collider too: it has no mass. An end can be clamped, which pins its neighbour one segment along an axis.
- **Bending** is a distance constraint between every second particle, its compliance from `stiffness`. Near straight its effect is weak by nature (the distance hardly changes with a small bend): a stiffness of 1 makes a rope droop less, not a rod.
- **The collider** is a callable that answers how far to push a point out of the obstacles; it is asked for each particle and each middle of a segment, after the lengths, so what it pushed out ends the substep outside. Friction takes the slide of the substep against the push.
- **Determinism:** a fixed order of the constraints, no libm trigonometry, and the float rule of the module (`../CLAUDE.md`, "Determinism"): the same calls give the same bits.
- **Allocation:** `Lay()` allocates, pinning and stepping do not.

Tests: `tests/BECore/Physics/PhysicsRopeSolverTest.cpp`.
