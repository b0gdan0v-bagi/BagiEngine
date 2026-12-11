# Jolt side of the Physics module

The engine's side of Jolt Physics (`src/Modules/JoltPhysics/`, its `README.md` says what was taken and which options are pinned): process-wide hooks and, later, a job system on the `ThreadPool`. Only this module and its tests include a Jolt header (`Jolt` is linked `PRIVATE`); no public header of the module does. Nothing here is a world yet: `physics-world-3d` builds on it. The folder has its own file because `../../../CLAUDE.md` is at its size limit; fold it in once that has room.

Each Jolt include block sits between `// clang-format off` and `// clang-format on` with `<Jolt/Jolt.h>` first: Jolt requires it, and the formatter sorts `<Jolt/Core/...>` before it.

## Hooks (`JoltRuntime`)

- Allocator, trace and assert hooks, set once for the process before `main`. A block Jolt made before the allocator hook would be freed by the wrong function, so a static initializer that calls Jolt calls `JoltRuntime::Install()` first. Never `JPH::RegisterDefaultAllocator()`: it would replace the hooks.
- **Blocks come from the global `operator new`**, so the allocation tracker counts them under the name `jolt`. Jolt's free hooks are told neither a size nor an alignment: a plain block is freed with the plain `operator delete`, and **every aligned block gets one fixed alignment** (`kAlignedBlockAlignment`, at least what Jolt asks for, with an `ASSERT` on a larger request). `GetMemoryStats()` therefore counts blocks and the bytes asked for, and no byte count goes down.
- A Jolt assertion is an engine assertion and returns "no breakpoint". Where engine asserts are off, it returns "break", so Jolt traps as Box2D does. Jolt has assertions in `Debug` and `RelWithDebInfo` only (`JPH_ENABLE_ASSERTS` comes from the `Jolt` target).
- A Jolt trace is one warning of the engine log, tagged `[Jolt]`.
