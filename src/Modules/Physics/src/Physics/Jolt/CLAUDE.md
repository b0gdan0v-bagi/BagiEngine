# Jolt side of the Physics module

The engine's side of Jolt Physics (`src/Modules/JoltPhysics/`; its `README.md` says what was taken and which options are pinned): process-wide hooks and a job system on the `ThreadPool`. Only this module and its tests include a Jolt header (`Jolt` is linked `PRIVATE`); no public header of the module does. `JoltWorld` is the engine's `PhysicsSystem` (with its job system and temp allocator); `PhysicsWorld3D` builds the scene's world on it ("3D world"). The folder has its own file because `../../../CLAUDE.md` is at its size limit; fold it in once that has room.

Each Jolt include block sits between `// clang-format off` and `// clang-format on` with `<Jolt/Jolt.h>` first: Jolt requires it, and the formatter sorts `<Jolt/Core/...>` before it.

## Hooks (`JoltRuntime`)

- Allocator, trace and assert hooks, set once for the process before `main`. A block Jolt made before the allocator hook would be freed by the wrong function, so a static initializer that calls Jolt calls `JoltRuntime::Install()` first (`JoltJobSystem` does). Never `JPH::RegisterDefaultAllocator()`: it would replace the hooks.
- **Blocks come from the global `operator new`**, so the allocation tracker counts them under the name `jolt`. Jolt's free hooks are told neither a size nor an alignment: a plain block is freed with the plain `operator delete`, and **every aligned block gets one fixed alignment** (`kAlignedBlockAlignment`, at least what Jolt asks for, with an `ASSERT` on a larger request). `GetMemoryStats()` therefore counts blocks and the bytes asked for, and no byte count goes down.
- A Jolt assertion is an engine assertion and returns "no breakpoint". Where engine asserts are off, it returns "break", so Jolt traps as Box2D does. Jolt has assertions in `Debug` and `RelWithDebInfo` only (`JPH_ENABLE_ASSERTS` comes from the `Jolt` target).
- A Jolt trace is one warning of the engine log, tagged `[Jolt]`.

## Job system (`JoltJobSystem`)

Contract in `JoltJobSystem.h`; what the code does not say:

- **A step needs no free worker.** The base (`JobSystemWithBarrier::WaitForJobs`) runs the jobs of its barrier on the waiting thread, and `Job::Execute` runs a job once, so the pool only speeds a step up. This is the property `TaskSystem/CLAUDE.md`, "Fork and join", asks for: a step on a pool whose workers are all busy, or from a pool job, finishes.
- **`QueueJob` is called from any thread**: a finishing job queues the jobs that waited for it. Box2D's bridge is called from the stepping thread only and needs no lock; this one has a mutex on a ring of waiting jobs.
- **A task of the pool takes the oldest waiting job, not a job of its own.** A task that held its job would keep it until a worker got to it, and with the workers busy the jobs the waiting thread had run would never be freed: a few steps would use up `maxJobs`. The tasks share the queue by reference and a closed queue makes them no-ops, so the job system is destroyed without waiting for a busy pool; it waits only for the job a worker is running. Done jobs that no task has popped are released when a wait for a barrier ends.
- **The concurrency is constant**: workers plus the waiting thread; a pool without workers (none, or `ThreadPool(InlineTag{})`) means one, and a job runs inside the call that queues it.
- **Barriers are the limit of overlapping steps**: each `PhysicsSystem::Update` holds up to `cMaxPhysicsBarriers`, and a job system out of them returns `nullptr` from `CreateBarrier`. Worlds that step at once on one job system pass the sum.
- Destroy a job system after every world that stepped on it, and before the pool.
- **A steady step is not allocation free yet, and the bridge is not why.** In `macos-profile` an awake stack of 20 boxes still makes about two heap blocks per step with no worker and the same with two; the jobs, the ring and the pool's tasks (`Submit` of a 8-byte capture) allocate none. Those blocks are Jolt's own (its `JobFunction` is a `std::function` that each job copies), outside the engine's arenas. `physics-world-3d` meets this number first.

## Determinism

The same steps give the same bits with any number of workers and on every platform, as long as:

- every source that includes a Jolt header compiles with `BE_DETERMINISTIC_FLOAT_OPTION` (`cmake/BagiEngine.cmake`; Jolt's inline math compiles in the includer), `JPH_CROSS_PLATFORM_DETERMINISTIC` comes from the `Jolt` target, and never fast math;
- no `-m` instruction-set flag reaches the module: clang rejects a source whose target features differ from the precompiled header of `BECoreModule`, so the wrapper pins every `USE_*` option off (x86 stays on SSE2, the web page runs scalar code).

The one reference is `JoltJobSystemTest`: equal bits with no pool, two and four workers. There is no golden number yet; a miss means the build or the bridge is wrong, not that a number needs updating.

## 3D world (`PhysicsWorld3D`)

The 3D twin of the 2D world, for the same `RigidBodyComponent` and sphere, box and capsule colliders. The rules of `../../../CLAUDE.md` ("Bodies and shapes", "A step", "What is refused") hold unless said otherwise here.

- **Which world runs.** Every physics component registers with the 2D and the 3D system, so the order of nodes in a file does not matter; the system whose world component the scene has steps (`FindWorldKind`). A scene with both runs 2D only, and the 3D component logs one error. The Jolt world is built at the first step and dropped with the running component; `unitsPerMeter`, `collisionSteps` and `maxBodies` (Jolt reserves its tables at the build) drop it, `gravity` applies at once.
- **Units and axes.** +Y up, gravity (0, -9.81, 0), `unitsPerMeter` 1, density in kg/m^3, all three components of both velocities. Jolt has no unit of its own: lengths into it are metres.
- **Pose (`PhysicsPose3D`).** The origin of a body is the position of its node: a `RectComponent` moves nothing and only sizes shapes of 0. Composed from the local values with Jolt's math (never the world cache of `TransformComponent`), so the bits are those of every platform. A scale above a body and from a collider's node up to the body's node, the body's own included, must be even and positive: a shape bakes it into its sizes (no `ScaledShape`). The write-back writes the position when the body moved and the whole rotation only when it turned, so an authored rotation keeps its bits.
- **Shapes (`ColliderShapeBuilder3D`).** A capsule is a real capsule on X, Y or Z; a size of 0 fits the node's rect (a box's z and a capsule's height: the smaller side). Offset, turn and scale go into a `RotatedTranslatedShape` only when the shape is off the body's origin. The shapes of a body are one shape or a `MutableCompoundShape`, each with its own density, so the masses add. Jolt keeps friction and restitution per body: a body's are those of its first collider with a shape. `Polygon2D` and `Chain2D` make no shape (an error). The shape of a `sensor` collider stays out of its body's, so it adds no mass and pushes nothing; `UpdatePhysicsSensors3D` puts it to the narrow phase on its owner's pose after each step, and a body with only sensors is made with an `EmptyShape` (no mass, no gravity).
- **A step** (`PhysicsWorld3D::Step`): compact, build, read structure, `SyncPhysicsBodies3D` (refusals, teleports, drives), `SyncPhysicsColliders3D` (a shape anew when its placement or a field changed), `SyncPhysicsBodyShapes3D` (the Jolt body made when it has a shape and is not refused, given a new shape and mass when its set of shapes changed, taken when it has none), `Update`, settle, write-back. The comparison of shape pointers finds a removed collider with no hook. A body without mass (no shape has a density) is 1 kg with no gravity.
- **Writes from outside** are found as in 2D (a body keeps what it took from its node). A kinematic body whose parents alone moved is driven with `MoveKinematic` on top of its own velocity; one with no velocity writes nothing back. A disabled body leaves the system and comes back with the velocities of its fields. Every body is made with `mAllowDynamicOrKinematic`, so a write of `bodyType` is `SetMotionType` and keeps the velocities.
- **Write-back** compares every non-static body in the system, not Jolt's active list: a body that falls asleep in a step has left the list with its last move unwritten.
- **Not there yet:** contacts and events, sensors, layers and masks (two object layers: `JoltLayers.h`), pause and step for 3D, hull and mesh colliders, joints, queries, debug draw, interpolation (2D has none either).
- **Findings.** `content_validate` runs the 3D rules when the scene's `FindWorldKind` is 3D: the same refusals as a run, values in metres and a 2D shape.

## A new Jolt tag

`src/Modules/JoltPhysics/README.md`, "Update". Then check what the bridges rely on: `Allocate` / `Free` and the aligned pair still carry no size or alignment; `JobSystemWithBarrier::BarrierImpl::Wait` still runs the jobs of its barrier on the waiting thread and `Job::Execute` is still once-only; `cMaxPhysicsJobs` and `cMaxPhysicsBarriers`; that `FixedSizeFreeList` still takes a page size of a power of two; and the setup of upstream's `HelloWorld`, which `tests/BECore/Physics/JoltTestWorld.h` follows.
