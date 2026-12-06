# Physics Module Guidelines

## Overview

2D physics over Box2D (vendored in `src/Modules/box2d/`): the components of a scene's physics world, and under them the process-wide hooks and the bridge from Box2D's tasks to a `ThreadPool`. **Only this module includes Box2D** (and its tests). BECore knows nothing of it, and a game uses `PhysicsWorld2D.h`, `PhysicsVec3.h` and `Components/`, which include no `box2d/` header (`box2d` is linked `PRIVATE`); the headers that do are in `Internal/`, for the sources of this module and its tests. Links `BECoreModule` and `TaskSystemModule`; every executable of `be_link_engine` links it `WHOLE_ARCHIVE`.

## World (`PhysicsWorld2D`)

- A scene system that every physics component makes and registers with, **only from a node of the live tree** (`SceneNode::TryGetScene()`; the component's own stays set in a removed subtree, which never gets `OnDetached`).
- `PhysicsWorld2DComponent` enables it. The first one registered runs; the others wait. The Box2D world is built at the first simulation step and dropped when the running component leaves, so a scene that is not stepped has none. A disabled one gets no step, which pauses the world.
- A write of `gravity` applies at once; one of `unitsPerMeter` or `subSteps` drops the world, and the next step builds it **from the components**: the transforms as they are, the velocity fields and not what the bodies had reached.
- Threads (`physicsThreads` of the application config, or `SetThreadCount()`) are read at a build.

## Units

Positions, sizes, offsets and linear velocities are in scene units (+Y down, as the scene: nothing is flipped); gravity is in m/s^2, angular velocity in rad/s, density in kg/m^2. `unitsPerMeter` of the world divides on the way into Box2D; Box2D's own length unit is left alone.

## Bodies and shapes

- A body needs a `RigidBodyComponent` and a `TransformComponent`. Its origin is the pivot of the node's box in the world.
- A shape belongs to the body of its own node. Its offset is from the centre of the node's box, and geometry and offset are scaled by the node's scale. A shape with no usable size is not made.
- A disabled body stays in the world, switched off, and starts with the velocities of its fields when switched on; a disabled collider has no shape. **A dynamic body without mass (no enabled shape with a density) is not pulled by gravity.**
- Layers are names; a world gives each a bit as a shape first asks for it, and a mask is the layers a shape meets.
- **Above a body every scale is uniform and positive**, else no body is made. The node's own scale may be anything.

## A step

In the simulation pass (after the fixed one): changes since the last step (bodies, then shapes; a world just built takes them in **tree order**, later ones in the order they registered), `b2World_Step`, then the move events write the transforms of the bodies that moved. A rotation is written only when the body turned, since the write replaces a tilt off the Z axis. A component that leaves takes its body or shape at once; what is added waits for the step.

## 3D-ready data

Every vector field and accessor of a component is 3D (`PhysicsVec3`: a zero z is not written), so a 3D world can read the same content. The 2D world reads x and y of a vector, z of an angular velocity, and the heading of a rotation.

## Hooks (`Box2dRuntime`)

- Allocator, assert and log hooks, set once for the process before `main`. A block Box2D made before the allocator hook would be freed by the wrong function, so a static initializer that calls Box2D calls `Box2dRuntime::Install()` first.
- Blocks come from the global aligned `operator new`, so the allocation tracker counts them; `GetMemoryStats()` counts them without it.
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
- Box2D keeps upstream's SIMD choice and single precision (`src/Modules/box2d/CMakeLists.txt`).

The other modules are compiled with floating-point contraction, so a value that must be bit-equal across platforms is computed inside this module: every number that reaches Box2D or a transform comes from the local values of the transforms, composed with Box2D's inline math (`Internal/PhysicsPose`), never from the world cache of `TransformComponent`, `Mat4`, `Affine2D` or the trigonometry of libm. The reference is upstream's: the determinism tests step the scene of `box2d/shared/determinism.c` and expect the numbers of its header, so a miss means the build or the bridge changed the math, not that a number needs updating.

## A new Box2D tag

`src/Modules/box2d/README.md`, "Update". Then check what the bridge relies on: the limits `B2_MAX_TASKS` and `B2_MAX_WORKERS`, which thread calls the task callbacks, that every task is finished before the step returns, and that the solver still makes progress when no task starts before its finish.

## Tests

`tests/BECore/Physics/`, in `BagiEngineTests` (suites `Physics*`, `Box2d*`).
