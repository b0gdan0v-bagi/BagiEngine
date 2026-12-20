# Ropes of the 3D world

## Why an own chain

A rope is the engine's own particle chain that asks Jolt's queries what is in its way; it is neither a Jolt soft body nor a chain of rigid bodies. A soft body is a body of the world, which queries, sensors, characters, the write-back and the layers of each collider would all have to leave out, and it collides by its vertices only.

## The component (`RopeComponent`, `PhysicsRopes3D`)

The component is a record of `PhysicsWorld3D`, stepped after the bodies of a step were written into their nodes and before the contacts are sent, since a handler of those may drop the world.

- **3D only.** A scene that the 2D world simulates lays no rope: one error per component.
- **Pins** name a node by its path, resolved every step (a rename or a removal needs no hook) and composed from the local values of the transforms, never the world cache, so a node pin has the same bits on every platform (a joint pin those of the pose it read). A clamped end leaves along the -Y of the node turned by the pin's `rotation`.
- **A joint pin** (`joint`, a node of the model of `node`'s `ModelRendererComponent`) holds by that node of the pose. The physics step runs before the animators, so the pose read is that of the last frame, or the rest one before the first. The name is searched again after a reload of the model.
- **A switch** (a pin written, or `SetPin()` with a time of its own) is no jump: the end goes from where it was to where the new pin holds, in the time of the world's steps, its turn from the way the chain left it. Freeing an end or pinning a free one is no switch.
- **A pin that names nothing** (no node or joint, an uneven scale, or a place out of reach) lays no rope; a rope that hangs already keeps that end where it was. Either way one error, repeated only after the cause went and came back.
- **Laid anew**, from the pins as they are: after `segments`, `length` or the set of pinned ends changed, after the component was switched off and on, with a new world, and when the place an end is held at jumped farther than the rope is long in one step (followed, it would whip across the scene). A change of where a pin holds or of another field reaches the hanging rope.
- **Laid** straight between two pins or, when longer than that, bent in the middle the way of gravity; with a free end it hangs from the pinned one, with two from the component's node.
- A value out of range is clamped, with one error per write and a `content_validate` finding.

## The joints a rope drives (`joints`, `RopeSkinOutput3D`)

A rope is seen through the skinned mesh of the model on its own node: a particle per named joint, laid as the joints lie at rest and moved onto the pins. The list, or a reload of the model, lays it anew; a scale written later waits for the next laying.

- **The write comes after the animators**, by the global `SceneUpdateEvent`, for the active scene and a built world only. It moves the drawn ends onto the places their pins name in this frame and spreads the difference along the chain, so a hand does not slip from a hose by the frame the simulation is behind; the simulation and `GetParticles()` are not touched.
- **Attachments** (`BoneAttachmentComponent`) follow just before the write and again after it: a pin to a node one carries reads this frame's place, and one on a driven joint does not lag.
- **A joint** takes the place of its particle and its rest turn carried along the chain by the shortest arcs, so it gets no twist; its scale and every other node stay as the pose had them, so an animator of the same model goes on playing them. Joints under one parent and joints in a chain both do.
- **A clamped end** turns its joint exactly as the pin is turned, and the chain leaves it as it does at rest. A twist the turn of `end` brings is shared out along the joints, the short way round, so no one segment pinches the skin; past half a turn it goes the other way round.
- **The model needs `exactBounds`**: the box of every pose made at the first draw does not see a pose set by code, so the mesh is else culled when it swings out.
- **One rope per set of joints**: two would write over each other, and a pin to a joint the rope itself drives follows itself.

## Debug draw

Under the `shapes` layer of the physics debug draw: the segments, a ring of `radius` about each particle and a point on each pinned end. Of a built world the particles of the last step; without one the chain a first step would lay (`PreviewPhysicsRope3D`, which writes no record), and nothing where a step would refuse it.

## Collision (`RopeObstacles3D`)

A rope meets the colliders of **static and kinematic** bodies, characters included, that a query with `collidesWith` as its layers would: on, not a sensor, the collider's mask not asked. It is one way: a rope pushes and pulls no body, and passes through dynamic ones, which would not give way.

- The obstacles are gathered once a step, from the box the rope can reach, and applied in the order of (body, sub shape), so the answer does not depend on the broad phase. Every substep meets them where the step left them: a kinematic body that moves more than its own size in a step may pass through.
- The rope is **spheres** at its particles and at the middles of its segments, so something thinner than the gaps passes between them. A `radius` of 0 is taken as the least size a shape has.
- A rope **laid** through an obstacle comes out on the nearest side of each sphere, so it may hang under a table it was meant to lie on. A mesh is one-sided: what is behind a triangle stays there.
- Friction is against the world standing still: what lies on a moving body is not carried along.

## Determinism and saves

- A scene whose ropes hang from node pins over static and kinematic colliders gives the same particle bits on every thread count and platform, read from XML or from the binary form, and with its world built anew. What a pin reads is what bounds it: a pin composed from a pose that is not the same everywhere takes the rope with it.
- A rope moves no body, so the bodies of a scene step as without it.
- A saved scene holds the fields of a rope and nothing of where it hangs: it is laid from its pins again.

## The solver (`RopeSolver3D`)

Particles of one mass in **metres** and seconds, stepped by XPBD in `kSubsteps` substeps; no scene, component or service. A substep: integrate (the damping takes speed, gravity adds it), the pinned particles go a share of the way to their targets, bending, lengths, the collider.

- **Lengths do not give.** The equations of all segments are solved together (a chain makes them tridiagonal), so a long chain stretches no more than a short one. The one exception is asked for: two pins farther apart than the chain between them make its segments longer, all in the same proportion.
- A pin holds its particle against everything, the collider too: it has no mass. An end can be clamped, which pins its neighbour one segment along an axis.
- **Bending** is a distance constraint between every second particle, its compliance from `stiffness`. Near straight its effect is weak by nature (the distance hardly changes with a small bend): a stiffness of 1 makes a rope droop less, not a rod.
- **The collider** is a callable that answers how far to push a point out of the obstacles; it is asked for each particle and each middle of a segment, after the lengths, so what it pushed out ends the substep outside. A push gives no speed away from the obstacle (a particle that starts deep inside one would else be thrown), and friction takes the slide of the substep against it.
- **Determinism:** a fixed order of the constraints, no libm trigonometry, and the float rule of the module (`../CLAUDE.md`, "Determinism"): the same calls give the same bits.
- **Allocation:** `Lay()` allocates, pinning and stepping do not.

Tests: `tests/BECore/Physics/PhysicsRopeSolverTest.cpp` (the solver), `PhysicsRopeTest.cpp` (the component), `PhysicsRopePinTest.cpp` (joint pins and switches), `PhysicsRopeSkinTest.cpp` (the joints it drives; with attachments, `tests/BECore/BoneAttachmentComponentTest.cpp`), `PhysicsRopeCollisionTest.cpp` (what it meets), `PhysicsRopeDeterminismTest.cpp` (the reference bits).
