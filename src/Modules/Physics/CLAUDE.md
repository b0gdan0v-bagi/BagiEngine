# Physics Module Guidelines

## Overview

The engine's side of Box2D (vendored in `src/Modules/box2d/`): the process-wide hooks and the bridge from Box2D's tasks to a `ThreadPool`. **Only this module includes Box2D** (and its tests); its public headers include no `box2d/` header, and `box2d` is linked `PRIVATE`. Links `BECoreModule` and `TaskSystemModule`; every executable of `be_link_engine` links it `WHOLE_ARCHIVE`.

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

The other modules are compiled with floating-point contraction, so a value that must be bit-equal across platforms is computed inside this module. The reference is upstream's: the determinism tests step the scene of `box2d/shared/determinism.c` and expect the numbers of its header, so a miss means the build or the bridge changed the math, not that a number needs updating.

## A new Box2D tag

`src/Modules/box2d/README.md`, "Update". Then check what the bridge relies on: the limits `B2_MAX_TASKS` and `B2_MAX_WORKERS`, which thread calls the task callbacks, that every task is finished before the step returns, and that the solver still makes progress when no task starts before its finish.

## Tests

`tests/BECore/Physics/`, in `BagiEngineTests` (suites `Physics*`, `Box2d*`).
