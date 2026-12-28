# Physics Module Guidelines

## Overview

2D physics over Box2D and 3D over Jolt (`src/Physics/Jolt/CLAUDE.md`) through the same components. **Only this module and its tests include Box2D and Jolt** (`PRIVATE` links): the headers an app uses include neither, those that do are in `Internal/`. BECore knows nothing of this module.

Ropes (`RopeComponent`) are of the 3D world only: `src/Physics/Jolt/Rope/CLAUDE.md`. So are paths on foot (`src/Physics/Jolt/Navigation/CLAUDE.md`) and a character that walks one (`src/Physics/Jolt/Character/CLAUDE.md`, "Walk").

An origin shift of the scene moves the 3D world with it; the 2D one does not follow (`BECore/Scene/Origin/CLAUDE.md`).

A rule of both worlds that names no solver (when a fault is logged again, what a write makes stale) goes into `Internal/PhysicsRecordRules.h`, not into a sync: copies of one have drifted apart. So do the list of world components (`Internal/PhysicsWorldList.h`) and the walk up the parents (`Internal/PhysicsFrameChain.h`).

## World (`PhysicsWorld2D`)

- A physics component registers with the world **only from a node of the live tree** (`SceneNode::TryGetScene()`; the component's own stays set in a removed subtree, which never gets `OnDetached`).
- Lifetime, settings and units: the headers.
- Every vector field of a component is 3D (`PhysicsVec3`, which scripts and the schema take as a `Vec3` by its `MathBase`), so both worlds read one content; the 2D world reads x and y of a vector, z of an angular velocity, the sign of z of a hinge's axis and the heading of a rotation.
- A world built anew is built **from the components**: the transforms as they are, the velocity fields and not what the bodies had reached (a load of a state dump excepted: "State dump").

## Bodies and shapes

- A collider belongs to the body of its node, else of the nearest ancestor with a `RigidBodyComponent`, disabled or refused ones included; with none it takes no part (in 3D a character controller takes the colliders on and below its node, down to the next body).
- Under an unevenly scaled body a turned box becomes a parallelogram; a circle stays round, as large as the larger stretch.
- A disabled body stays in the world, switched off. **A dynamic body without mass (no enabled shape with a density) is not pulled by gravity.**
- `RigidBodyComponent` and `SphereColliderComponent` are pooled: made and freed on one thread.

## What is refused

No number of a file or a client reaches Box2D unchecked (`Internal/PhysicsRules`), where a refused input is an assertion. A value out of range is clamped, an impossible shape or body left out; either is one `LOG_ERROR` naming the node (a dropped hull point: `LOG_WARNING`), repeated only after a write of the component or after the cause went and came back, and a `content_validate` finding.

- **No body:** no transform; a scale above it that is not even and positive; a dynamic body below one that is not static (they would fight over the pose); a place too far or not a number. It comes back at the first step after the cause went.
- **No shape:** an uneven scale between its node and the body's; a size Box2D cannot hold; a size of 0 that should fit a box the node has not; a model missing or unbuildable. The body node's own scale and the collider node's may be uneven or negative; a scale of 0 gives no shape, no error.

## A step

In the simulation pass, after the fixed one: what came and went (a new world takes bodies, shapes, then joints, in **tree order**, later ones in registration order), writes from outside, the solve, the transforms of moved bodies, the contacts.

- Writes from outside are found by comparing with what a body or shape last took or wrote: a setter, tween, drag or undo needs no hook.
- The body's own transform or box changed: a **teleport**, velocity kept. Only a parent moved: a static or dynamic body teleports, a kinematic one is **driven** there on top of its own velocity, unless too far for Box2D's speed cap. What touched a teleported or reshaped body wakes.
- Parents are read ahead of the step, so a **static or kinematic child of a body that moves in the step follows one step later**.
- Fields are not compared: a write reaches the live world through a setter or `OnPropertyWritten(field)`; with no field named, a body applies only the fields that differ from what it last took, so an inspector edit of the damping keeps the velocity reached.
- A rotation is written only when the body turned, since the write replaces a tilt off the Z axis. A kinematic body writes nothing it has no velocity for: its node is the exact statement of where it was carried.
- A changed gravity of the world wakes its dynamic bodies, in both worlds: a sleeping one would not feel it.
- A component that leaves takes its body, shape or joint at once; what is added waits for the step.
- **Pushes** (`RigidBodyComponent::AddForce` and its kin) are at the centre of mass, with lengths in scene units, so an impulse of mass times a velocity gives that velocity. They only add up in the component. The running world takes them at its next step, after bodies and shapes are made (so one given before the body exists is not lost) and before the solve, and the body wakes. A force and a torque act for that step alone, so that none piles up into a launch: they are dropped while the physics is paused or no world component steps the body (none, the first disabled, or Box2D had no place for the world); impulses wait. A static, kinematic, disabled or refused body drops them, and a 2D body without mass does not move. A push that would change a speed by more than the world takes in one step is cut short.
- Ownership and joint targets are re-read when a body or collider comes or leaves, a body type is written, a joint comes or is repathed, or `Scene::GetMoveCount()` moved: a rename alone re-reads nothing.

## Joints

The headers of `JointComponent` and its kinds say what the fields mean and the traps of a kind.

- A joint is made at a step once both paths lead to a body in the world. It goes with either body, with its component or while that is disabled, and is made anew when the paths lead to other bodies; its zero is kept until then.
- **No joint:** a path to no node or to one without a `RigidBodyComponent` of its own; both the same body; an anchor or axis Box2D cannot take. A refused or unmade body: no joint, no message.
- A write applies at the next step; making, changing or removing a joint, or moving or reshaping its body, wakes both.

## Pause, step and statistics

The pause and the single step: `PhysicsSimulation.h`. Besides it:

- While paused, writes from outside wait and contacts stay. `StepOnce()` advances only the physics: no `SceneFixedUpdateEvent`, tween or task.
- It is refused as `NotPlaying` while the scenes are edited (it would move the authored scene past the undo history), `NotPaused`, or `NoWorld` (no active scene or world component, the running one disabled, or no place in Box2D for a world, which `CheckStep()` cannot foresee).
- The report's `contacts` counts the pairs Box2D tracks, touching or only close (3D: solid shapes in touch, no sensors), not the entries of `GetContacts()`. Without a built world its numbers are 0.
- The control methods `physics_pause` and `physics_step` (`PhysicsSimulationControl.h`) and the editor's Physics panel (`PhysicsPanelModel.h`) drive both.

## Contacts

`PhysicsWorld2D::GetContacts(kind)` is the dense array of what the last step saw (`PhysicsContacts.h`), complete for every shape; nothing is called from inside the solver. 3D has the same arrays, event and actions (`Jolt/CLAUDE.md`).

- While the world steps, a `SceneFixedUpdateEvent` handler reads each step once; other readers compare `GetStepCount()`, since a paused world keeps its arrays. Dropping the world empties them and reports no ends.
- A touch needs a dynamic body on one side; a sensor sees every kind of body, its own body's shapes excepted.
- **Ends of what was removed, disabled or remade come with the next step**, naming the nodes as they were. A shape made anew ends and begins its touches in one step. Box2D forgets who a destroyed shape was, so **every destruction of a shape or body goes through `Internal/PhysicsContactSync`**.
- A chain reports per segment: a body walking along it begins and ends touches with one collider.

**`PhysicsContactEvent`** (to read many, use the arrays):

- Sent last in a step: ends, then begins, then hits, so what counts touches stays right when a shape is made anew. A sensor and what entered it are both told; two sensors that see each other are two entries and told once each.
- A side is told only if its collider is attached, enabled and in the live tree **at that moment**, so a removed or disabled one hears no end of its own.
- A handler may remove either body or the world node, spawn bodies, write settings. Dropping or stepping the world from a handler ends the delivery.
- The solver has already pushed the shapes apart: no one-sided platform can be made with it.

**`TouchEvent`** is the begin and the end of a touch for scripts and data, which name no C++ type: the same sides as `NodeId`s (`Events/CLAUDE.md`, "The node of an event"), sent right after the `PhysicsContactEvent` of its side under the same conditions. No hits.

**Contact actions** (`ColliderComponent.h`) are the same from data, sent as `InputEvents::ActionEvent`. **For sensors and rare hits, not thousands a frame:** every listener filters all.

- The value is the other side's body node name; each side sends its own by the rules of the event, after it.
- `hitSpeedThreshold` of the world is the floor under `hitActionMinSpeed`; a negative minimum counts as 0, a NaN sends nothing (both are `content_validate` findings).
- Once per pair of shapes (a 3D collider of several collision parts: once per pair of colliders, `src/Physics/Jolt/CLAUDE.md`, "Contacts"): a remade one sends exit and enter (after an inspector edit of a collider too; a named write of an action field remakes nothing).

## State dump

The run state (`BECore/Dump/CLAUDE.md`) of a body that is enabled and not static is the velocities it has reached, of a character its velocity and a `Jump()` not yet stepped. A load writes no velocity field:

- The component holds the values until the world makes the body or the character, which takes them once, checked as fields are (`Internal/PhysicsRules`); a body that came through the load takes them at once.
- While they wait, `GetLinearVelocity()` and `GetAngularVelocity()` answer them, so a dump taken right after a load keeps them.
- A setter, a write of the velocity field or a switch off drops them: a later write wins.

## Debug draw

`PhysicsDebugDraw`: a process switch, off by default; the world of a scene's kind draws over it, in-app UI included (3D: `Jolt/CLAUDE.md`).

- Layers: shape outlines in Box2D's colours, which tell type and sleep apart; contacts; AABBs; joints.
- In 2D it draws outside the draw counters, so the frame statistics stay those of the scene.
- The control method is `physics_debug_draw` (`PhysicsDebugControl.h`).
- A joint or contact of bodies with no shape in the render output is left out.
- A 2D scene without a world outlines colliders from the components (no contacts, AABBs, joints or sleep state); what a world would refuse is left out, nothing logged.

## Editor handles

`ColliderHandles.h` (box, sphere and capsule, not their subclasses). An editor asks every frame, so a refusal formats no message and allocates nothing. A box stays symmetric and `offset` is never written.

`RopeHandles.h`: a handle per pinned end of a rope, seen through the camera of the 3D pass, so none without one or before the first draw. A drag writes that pin's `offset`, keeping the held point in the plane that faces the camera.

## Hooks (`Box2dRuntime`)

- Set once before `main`. A block made before the allocator hook would be freed by the wrong function, so a static initializer that calls Box2D calls `Box2dRuntime::Install()` first.
- **Box2D's blocks are recycled**: with the pooled components ("Bodies and shapes") a warmed-up churn of balls allocates nothing.
- The allocation tracker sees only the heap; `GetMemoryStats()` counts Box2D's requests.
- A Box2D assertion is an engine assertion. Where engine asserts are off Box2D traps instead, and upstream keeps its assertions in `RelWithDebInfo` (`B2_ENABLE_ASSERT`), so in the profile build a refused input ends the process; in `Release` Box2D has none.

## Task bridge (`Box2dTaskBridge`)

**Why fork and join**: solver tasks spin until the orchestrator is done, and the stepping thread can be the orchestrator, so a task no worker has taken must be runnable inside Box2D's "finish" (`TaskSystem/CLAUDE.md`, "Fork and join"); a step needs no free worker, but the workers that take solver tasks are busy for the whole solve. **Worlds are made and destroyed on one thread** (Box2D's global array is unlocked); different worlds may step at once.

## Determinism

Equal steps give the same bits on any platform and number of workers, as long as:

- every source that includes a Box2D header compiles with `BE_DETERMINISTIC_FLOAT_OPTION` (`cmake/BagiEngine.cmake`; Box2D's inline math compiles in the includer), and never with fast math;
- Box2D keeps upstream's SIMD choice and single precision (`src/Modules/box2d/CMakeLists.txt`); on the web that is WebAssembly SIMD, so every page needs a browser that has it (`tools/web/CLAUDE.md`).

Other modules compile with floating-point contraction, so a value that must be bit-equal across platforms is computed inside this module: every number that reaches Box2D or a transform comes from the local values of the transforms, composed with Box2D's inline math (`Internal/PhysicsPose`), never from the world cache of `TransformComponent`, `Mat4`, `Affine2D` or libm trigonometry.

Three references: `Box2dDeterminismTest` expects `box2d/shared/determinism.h` (Box2D and the bridge); `PhysicsDeterminismTest` and `PhysicsDeterminism3DTest`, `tests/BECore/Physics/data/DeterminismReference.txt` and `Determinism3DReference.txt` (3D: `Jolt/CLAUDE.md`). A miss means the build or the math changed, not that a number needs updating; a file is replaced by hand, from the lines the failing test prints, only when its scene changed on purpose. Taken on arm64 macOS: a Windows or x86 build giving the same lines is the cross-platform proof.

## A new Box2D tag

`src/Modules/box2d/README.md`, "Update"; then what the bridge relies on: `B2_MAX_TASKS`, `B2_MAX_WORKERS`, the thread of the callbacks, every task finished before the step returns, progress when no task starts before its finish.

## Tests

`tests/BECore/Physics/`. Allocations count only in `macos-profile` (Box2D's blocks: every build). Box2D grows a worker's lists at that worker's first such work, so a case that expects no Box2D block under changing contacts steps one thread.
