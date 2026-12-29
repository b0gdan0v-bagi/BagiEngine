# Origin shift

Far from zero 32-bit positions jitter, so a scene can move its origin with a camera or a player. Positions stay floats; only the accumulated origin (`Vec3d`) and what an app converts are doubles.

## Two kinds of position

- A **scene position** is what `TransformComponent`, `GetWorldMatrix()`, queries, events and the control API say. "World" in the code means this space.
- A **place** (`Vec3d`) is counted from the zero the scene started with, and a shift never moves it: `Scene::ToPlace()` / `ToScene()`, `Scene::GetOrigin()`. An app keeps places in whatever outlives a run (its saves, `bagi.store`).

## Asking for it

An `OriginShiftComponent` on the node to follow, `shiftDistance` in world units (0 is off); the first enabled one of the scene wins, and without one nothing ever moves. A script converts through it (`GetOrigin`, `ToScene`, `ToPlace`).

## When and in which order

At the start of `Scene::Update()` of the active scene, before the fixed steps, once the focus is further than `shiftDistance` from zero over the ground. The offset has no Y (large worlds are wide, so height fog, water levels and particle gravity keep their numbers) and is a multiple of a power of two, so positions near the focus lose it exactly and a pattern of the world position whose period divides it (a custom shader's) keeps its phase.

1. `SceneSystem::BeforeOriginShift()`: nothing has moved, for a system that compares what it last took from a node.
2. Every transform with no transform above it is moved; the nodes below follow with their local numbers. Disabled and hidden nodes too.
3. `IComponent::OnOriginShift()` of every component: only what it keeps in scene positions itself.
4. `SceneSystem::OnOriginShift()` of every system, **the one place a system registers**. Each overrides it, empty if it keeps no positions; the base logs an error, so a system nobody taught is not silently off.
5. The global `SceneOriginShiftedEvent` (`offset`), which a script hears by name.

The hooks of 1, 3 and 4 do not edit the tree.

## The picture

A shift moves nothing on screen. What is fixed against places counts the origin, in double: the texels of the shadow cascades (`DirectionalShadow::origin`) and the gusts of the wind (`Wind3D::origin`). The live particles of a 3D emitter move with their node, and a scattered field is uploaded anew from its placement, kept for that in a scene that asks for shifts, so neither the density map is loaded nor the copies placed again.

The renderer's history (the previous moment of the motion vectors and the temporal anti-aliasing) is moved by `Renderer3D::ShiftOrigin()`, called from `SceneSpatialSystem::OnOriginShift()`. The engine has no positional sound. What adds another effect that keeps a history, or a positional sound, overrides `SceneSystem::OnOriginShift()` and moves what it keeps.

## The 3D physics world

A built `PhysicsWorld3D` moves its bodies with their nodes without waking one, so velocities, sleep, contacts with their warm start and joints go on, and nothing begins or ends. It notes before the move which nodes say what it last took from them, so only a write that was pending then is taken as one. A body refused as too far is made once the shift brings it in reach. Jolt starts the sleep timer of an awake body anew.

A character keeps its ground state and velocity, and is found at its new place before the next step. A rope moves with what it remembers of itself and its ends, so it keeps swinging and is not laid anew.

## What says positions

The control API, state dumps and queries say scene positions; `scene_tree`, `scene_find` and a `<scene>` of a dump say the `origin` beside them. An app's own saves and `bagi.store` keep places.

- A Stop, a restart of the run, a scene read anew and a load of a dump set the origin with the positions (`Scene::RestoreOrigin()`): nothing is moved and nobody is told, the nodes are made after it.
- A save of a shifted scene is refused: places written back into floats would be rounded, and only a run shifts.

## What is not moved

- A transform with something laid out on the screen on its node or below it (`IComponent::KeepsPlaceOnOriginShift()`: a 2D box, a 2D camera, a skeleton, a 2D particle emitter) and nothing spatial there (a rigid body, a collider and a rope of a 3D scene are spatial): a 2D group whose boxes are on the children stays too. A focus under such a transform shifts nothing.
- A 2D physics world does not follow transparently, and logs an error: at the next step the bodies of moved nodes are teleported with them and wake. Nothing pulls a node back, and a node laid out on the screen keeps its place.
- A node with no transform of its own or above stands at the zero of scene positions, so what is spatial on it changes its place at every shift: give it a transform.

## Traps

- A tween or an animation clip that writes the position of a node with no transform above writes scene positions from before the shift: put an animated node under a parent, or start it again on the event.
- A node file spawned at run time takes scene positions: convert a place with `ToScene`.
- A step of the scene history holds the scene positions of its time: an undo in a Play that crosses a shift writes them as they are.
