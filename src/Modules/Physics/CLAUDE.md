# Physics Module Guidelines

## Overview

2D physics over Box2D (`src/Modules/box2d/`): the components of a scene's physics world, and under them the process-wide hooks and a bridge from Box2D's tasks to a `ThreadPool`. **Only this module includes Box2D and Jolt** (and its tests; Jolt's side: `src/Physics/Jolt/CLAUDE.md`). BECore knows nothing of it, and a game uses `PhysicsWorld2D.h`, `PhysicsContacts.h`, `PhysicsDebugDraw.h`, `PhysicsSimulation.h`, `ColliderHandles.h`, `PhysicsVec3.h` and `Components/`, which include no `box2d/` header (`box2d` is linked `PRIVATE`); the headers that do are in `Internal/`, for the sources of this module and its tests. Links `BECoreModule` and `TaskSystemModule`; `RuntimeModule` links it, and every executable of `be_link_engine` links it `WHOLE_ARCHIVE`.

## World (`PhysicsWorld2D`)

- A scene system that every physics component makes and registers with, **only from a node of the live tree** (`SceneNode::TryGetScene()`; the component's own stays set in a removed subtree, which never gets `OnDetached`).
- `PhysicsWorld2DComponent` enables it. The first one registered runs; the others wait. The Box2D world is built at its first step and dropped when the running component leaves, so a scene that is not stepped has none. A disabled one gets no step, which pauses the world.
- A write of `gravity` or `hitSpeedThreshold` applies at once; one of `unitsPerMeter` or `subSteps` drops the world, and the next step builds it **from the components**: the transforms as they are, the velocity fields and not what the bodies had reached.
- Threads (`physicsThreads` of the application config, or `SetThreadCount()`) are read at a build; `GetThreadCount()` says what the built world got.

## Units

Positions, sizes, offsets and linear velocities are in scene units (+Y down, as the scene: nothing is flipped); gravity is in m/s^2, angular velocity in rad/s, density in kg/m^2. `unitsPerMeter` of the world divides on the way into Box2D; Box2D's own length unit is left alone.

## Bodies and shapes

- A body needs a `RigidBodyComponent` and a `TransformComponent`. Its origin is the pivot of the node's box in the world.
- A collider belongs to the body of its node, else of the nearest ancestor with a `RigidBodyComponent`, disabled or refused ones included; with none it takes no part. Its offset is from the centre of its node's box; geometry and offset are scaled by the scales from its node up. A box turned under a body whose scale is uneven becomes a parallelogram; a circle stays round, as large as the larger stretch.
- Shapes (`Internal/ColliderShapeBuilder` holds the geometry; the headers say what each field means): a capsule is a circle along Z or when short; a polygon is the convex hull of its points; a chain is **2D only**, one-sided, and has no mass, so a dynamic body refuses it; the hull and the mesh of a model are **3D only** (an error in a 2D scene).
- A disabled body stays in the world, switched off, and starts with the velocities of its fields when switched on; a disabled collider has no shape. **A dynamic body without mass (no enabled shape with a density) is not pulled by gravity.**
- Layers are names; a world gives each a bit as a shape first asks for it, and a mask is the layers a shape meets.
- `RigidBodyComponent` and `SphereColliderComponent` are pooled (made and freed on one thread) and Box2D's blocks are recycled ("Hooks"), so a warmed-up churn of balls allocates nothing.

## What is refused

No number of a file or a client reaches Box2D unchecked (`Internal/PhysicsRules`, which holds the ranges), since a refused input there is an assertion. A value out of range is clamped; a shape or a body that cannot be made is left out. Either is one `LOG_ERROR` naming the node, repeated only after a write of the component or after the cause went and came back, and the same finding of `content_validate`; a warning (a point a polygon's hull drops) is a `LOG_WARNING` the same way.

- **No body:** no transform; a scale above it that is not even and positive; a dynamic body below one that is not static (the two would fight over the pose); a place too far or not a number. The body comes back at the first step after the cause went.
- **No shape:** an uneven scale between its node and the body's; a size Box2D cannot hold; a size of 0 that should fit a box the node has not; a model missing or unbuildable. The body node's own scale and the collider node's may be uneven or negative; a scale of 0 gives no shape and no error.

## A step

In the simulation pass (after the fixed one): what came and went (a world just built takes bodies, then shapes, then joints, in **tree order**, later ones in the order they registered), then **writes from outside**, `b2World_Step`, the move events write the transforms of the bodies that moved, and the contacts of the step are copied out ("Contacts").

- Writes from outside are found by comparing: a body keeps what it last took from its node or wrote into it (local pose, pivot, the composed pose above), a shape where it was last put (`ColliderPlacement`). So a setter, a tween, a drag or an undo needs no hook, and what nobody touched is neither remade nor rewritten.
- The body's own transform or box changed: a **teleport**, velocity kept. Only a parent moved: a static or dynamic body teleports, a kinematic one is **driven** there on top of its own velocity, which it gets back after the step; too long a way for Box2D's speed cap is a teleport. What touched a teleported or reshaped body wakes, before and after the step.
- Parents are read ahead of the step, so a **static or kinematic child of a body that moves in the step follows one step later**.
- Ownership and the targets of joints are read again when a body or a collider comes or leaves, a body type is written, a joint comes or is repathed, or `Scene::GetMoveCount()` moved.
- Fields are not compared: a write reaches the live world through a setter or `OnPropertyWritten(field)`; with no field named, a body applies only the fields that differ from what it last took, so an inspector edit of the damping keeps the velocity reached.
- A rotation is written only when the body turned, since the write replaces a tilt off the Z axis. A kinematic body writes nothing it has no velocity for: its node is the exact statement of where it was carried.
- A component that leaves takes its body, shape or joint at once; what is added waits for the step.

## Joints

A `JointComponent` (revolute, prismatic, distance, weld) joins the bodies of two nodes it names by path; its header and those of the kinds say what the fields mean and their units (`Internal/PhysicsJointSync`).

- A joint is made at a step once both paths lead to a body that is in the world. It goes with either body, with its component or while that is disabled, and is made anew when the paths lead to other bodies. Making or removing one wakes both bodies; without it two that overlap collide again.
- **The zero** of a joint is how the two bodies are turned against each other as it is made, and a distance joint's `length` of 0 the way between its anchors then, so what is authored in place stays there. Both are kept until the joint is made anew.
- Only a slider has frames turned by its `axis`, taken through the scales of body A's node. Its default is along Z, as a hinge's, so **a 2D slider has to set its axis**. Box2D holds a distance joint without `enableSpring` rigid, whatever its limit and motor say.
- **No joint:** a path to no node, or to one without a `RigidBodyComponent` of its own; both the same body; an anchor or axis Box2D cannot take. A body that is itself refused or not yet made gives no joint and no message of the joint's.
- A write reaches the joint at the next step, which keeps it (and its zero) unless the bodies changed; anchors and a slider's axis are read at every step. What changes a joint, or moves or reshapes one of its bodies, wakes both.
- Paths are read when ownership is ("A step"): a rename alone re-reads nothing.

## Pause, step and statistics

`PhysicsSimulation` stops the physics apart from the game, to look at one step at a time.

- The pause is one switch for the process, off by default, not saved and left alone by Play and Stop. A paused simulation pass steps nothing: writes from outside wait for the next step, and the contacts of the last one stay. A disabled world component pauses one world the same way.
- `StepOnce()` is the component's own step with the fixed delta of `Time`, so it syncs, writes transforms and delivers contacts as a pass does, and works while the game is paused. Only the physics advances: no `SceneFixedUpdateEvent`, tween or task.
- It is refused as `NotPlaying` while the scenes are edited (it would move the authored scene outside the undo history), `NotPaused`, or `NoWorld` (no active scene or world component, the running one disabled, or Box2D has no place for a world). `CheckStep()` asks the same without building anything, so it cannot foresee the last.
- `MakeReport()` reads the world of the active scene, 2D or 3D; without a built one every number is 0. `contacts` counts the pairs Box2D tracks, touching or only close (3D: the pairs of solid shapes in touch, sensors not counted), not the entries of `GetContacts()`.
- The control methods `physics_pause {paused?}` and `physics_step {}` (`PhysicsSimulationControl`, registered by `Application`) answer the report. A `paused` that is no boolean is `invalid_params`; a refused step is `not_playing`, `not_paused` or `no_world`. The step runs inside the call, a safe point of the frame, so under `--manual-clock` it needs no `step` of the game.
- The editor's Physics panel (`src/Widgets/PhysicsPanel/`) shows the report and drives both; its Step waits for the next `NewFrameEvent`, outside the widgets' update, and its model resumes the physics when it dies, so the Game mode is never left frozen.

## Contacts

`PhysicsWorld2D::GetContacts(kind)` is the dense array of what the last step saw (`PhysicsContacts.h`), complete for every shape of the world; nothing is called from inside the solver. `PhysicsWorld3D` has the same arrays, event and actions (one delivery, `Internal/PhysicsContactSend`); the differences: `src/Physics/Jolt/CLAUDE.md`, "3D world".

- The arrays live until the next step. While the world steps, a handler of `SceneFixedUpdateEvent` reads each step once (the fixed pass is ahead of the simulation pass); any other reader compares `GetStepCount()`, since a paused world keeps its last arrays. Dropping the world empties them and reports no ends.
- A touch needs a dynamic body on one side; a sensor sees every kind of body, shapes of its own body excepted.
- **Ends of what was removed, disabled or remade come with the next step**, naming the nodes as they were: the sides hold their objects, so a removed node is still readable (ask `TryGetScene()`). A shape that is made anew (a write of a collider, a changed placement) ends and begins its touches in one step. Box2D forgets who a destroyed shape was, so the module keeps that until the events are read (`Internal/PhysicsContactSync`): **every destruction of a shape or a body goes through it**.
- A chain reports per segment, so one body walking along it begins and ends touches with the same collider.

**`PhysicsContactEvent`** tells a collider with `reportContacts` of its own contacts; code that reads many reads the arrays instead and pays no dispatch.

- Sent as the last act of a step, one per contact and reporting side: ends, then begins, then hits, so what counts touches stays right when a shape is made anew. For a sensor both it and what entered it are told; two sensors that see each other are two entries of the arrays and still told once each.
- A side is told only if its collider is attached, enabled and in the live tree **at that moment**, so a removed or disabled one hears no end of its own: its partner does.
- A handler may remove either body or the world node, spawn bodies and write settings. Dropping the world or stepping it from a handler ends the delivery.
- One channel for all scenes (`Events/CLAUDE.md`): a subscriber filters on `self.node` or `self.collider`.
- It comes after the solver, which has already pushed the two shapes apart: a one-sided platform cannot be made with it.

**Contact actions** are the same from data: `enterAction` (a touch or a sensor begins), `exitAction` (it ends) and `hitAction` of a collider name an `InputEvents::ActionEvent` of the same delivery, which Bindings, `burstAction` of an emitter and the control API hear as any other. **Meant for sensors and rare hits, not for thousands of contacts a frame:** every listener filters every one.

- The value is the name of the other side's body node.
- Each side sends its own (what entered a sensor too), by the rules of the event above, the event first. Neither needs the other: no `reportContacts` for an action.
- `hitAction` is sent for a hit no slower than `hitActionMinSpeed` (scene units per second), on top of `hitSpeedThreshold` of the world, which stays the floor. A negative minimum counts as 0, one that is not a number sends nothing; both are findings of `content_validate`.
- Once per pair of shapes: a body of several shapes, or one walking along a chain, sends per shape or segment, and a remade shape sends exit and enter (an inspector edit of a collider too; a write of these four fields by name remakes nothing).

## Debug draw

`PhysicsDebugDraw` is one switch for the process, off by default, not saved and with no config key. While it is on, a world draws itself over its scene (`SceneSystem::DrawOverlay()`), in-game UI included.

- Layers of the options: shape outlines in Box2D's colours, which tell the body type and sleep apart; contact points and normals; the boxes of the broad phase; joints, however they were made.
- Box2D's callbacks fill a buffer of triangles that the world keeps (`Internal/PhysicsDebugGeometry`), drawn by one `DrawGeometry()` call outside the draw counters, so the frame statistics stay those of the scene.
- The control method `physics_debug_draw {enabled?, shapes?, bounds?, contacts?, joints?}` (`PhysicsDebugControl`, registered by `Application`) sets what is given and answers every option; a given one that is no boolean is `invalid_params` and changes nothing.
- No text is shown. Box2D finds bodies by their shapes in the render output, so a joint or a contact of bodies with none there is left out.
- While a scene has no Box2D world (never stepped, or dropped) the `shapes` layer outlines the colliders from the components, placed by the functions of the step; what a world would refuse is left out and nothing is logged or changed. There are no contacts, AABBs, joints or sleep state then, and a dynamic body shows as awake.

## Editor handles

`ColliderHandles.h` gives an editor the grips of a box, sphere or capsule collider (no other, subclasses neither) and the sizes a drag gives.

- The outline is of the shape a world would make now, read from the components through `ColliderShapeBuilder` and the placement of the step, so it needs no world. Enabled flags are not asked; where no shape would be made there are no handles. An editor asks every frame, so a refusal formats no message and allocates nothing.
- A box stays symmetric about its centre and `offset` is never written. A round shape that a capsule has become keeps the handles of both its sizes.
- A drag never stores 0, which means "fit the box of the node", and never less than still gives a shape. The sizes it does not drag keep their stored bits, a 0 included, so a cancel is exact.

## 3D-ready data

Every vector field and accessor of a component is 3D (`PhysicsVec3`: a zero z is not written), so the 3D world reads the same content (`src/Physics/Jolt/CLAUDE.md`, "3D world"). The 2D world reads x and y of a vector, z of an angular velocity, the sign of z of a hinge's axis and the heading of a rotation.

## Hooks (`Box2dRuntime`)

- Allocator, assert and log hooks, set once for the process before `main`. A block Box2D made before the allocator hook would be freed by the wrong function, so a static initializer that calls Box2D calls `Box2dRuntime::Install()` first.
- **Box2D's blocks are recycled**, since it takes and gives back blocks under any churn (the island of a new body, one that splits or falls asleep): the global aligned `operator new` is asked only when the list of the size class is empty, and what is kept goes back only with the free that leaves Box2D no block (the last world gone). A warmed-up churn allocates nothing.
- The allocation tracker (`box2d`) sees only what comes from the heap; `GetMemoryStats()` counts what Box2D asked for too, in every build.
- A Box2D assertion is an engine assertion. Where engine asserts are off, Box2D traps instead, and upstream keeps its assertions in `RelWithDebInfo` (`B2_ENABLE_ASSERT`), so in the profile build a refused input ends the process; in `Release` Box2D has none.

## Task bridge (`Box2dTaskBridge`)

Contract in `Box2dTaskBridge.h`; what the code does not say:

- **One bridge per world, and it outlives the world.** Box2D hands tasks over from the stepping thread only, so the slots need no lock.
- **Never `workerCount > 1` without the callbacks:** Box2D would then start threads of its own, outside the engine's pool, its names and its profiler.
- **Why fork and join** (`TaskSystem/CLAUDE.md`, "Fork and join"). Solver tasks spin until the orchestrator is done, and the stepping thread can be the orchestrator itself, so a task no worker has taken must be runnable inside Box2D's "finish". A step therefore needs no free worker. The other side: the workers that take solver tasks are busy for the whole solve.
- **Worlds are made and destroyed on one thread** (Box2D keeps them in an unlocked global array); different worlds may step at once.

## Determinism

The same steps give the same bits on every platform and with any number of workers, as long as:

- every source that includes a Box2D header compiles with `BE_DETERMINISTIC_FLOAT_OPTION` (`cmake/BagiEngine.cmake`; Box2D's inline math compiles in the includer), and never with fast math;
- Box2D keeps upstream's SIMD choice and single precision (`src/Modules/box2d/CMakeLists.txt`); on the web that is WebAssembly SIMD, so every page needs a browser that has it (`tools/web/CLAUDE.md`).

The other modules are compiled with floating-point contraction, so a value that must be bit-equal across platforms is computed inside this module: every number that reaches Box2D or a transform comes from the local values of the transforms, composed with Box2D's inline math (`Internal/PhysicsPose`), never from the world cache of `TransformComponent`, `Mat4`, `Affine2D` or the trigonometry of libm. There are two references. `Box2dDeterminismTest` expects the numbers of `box2d/shared/determinism.h` (Box2D and the bridge); `PhysicsDeterminismTest` those of `tests/BECore/Physics/data/DeterminismReference.txt` for `DeterminismScene.xml`. A miss means the build or the math changed, not that a number needs updating; the file is replaced by hand, from the lines the failing test prints, only when the scene changed on purpose. It was taken on arm64 macOS: a Windows or x86 build giving the same lines is the cross-platform proof (the engine tests do not run on the web or Android).

## A new Box2D tag

`src/Modules/box2d/README.md`, "Update". Then check what the bridge relies on: the limits `B2_MAX_TASKS` and `B2_MAX_WORKERS`, which thread calls the task callbacks, that every task is finished before the step returns, and that the solver still makes progress when no task starts before its finish.

## Tests

`tests/BECore/Physics/`, in `BagiEngineTests` (suites `Physics*`, `Box2d*`, `Jolt*`). Allocations are counted only in `macos-profile`, Box2D's blocks in every build. Box2D grows a worker's lists when that worker first has such work, so a case that expects Box2D to ask for no block under changing contacts steps one thread.
