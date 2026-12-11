# Physics: Jolt Physics is not vendored; no 3D physics library in the build

- Version: 0.46.3
- Entry: physics-jolt-vendor
- Date: 2026-12-11
- Bump: patch

## Added
- Jolt Physics 5.7.0 is vendored in `src/Modules/JoltPhysics` and linked by the Physics module; `Physics/Jolt/JoltRuntime.h` routes Jolt's allocator, trace and assert hooks to the engine's, and `Physics/Jolt/JoltJobSystem.h` runs Jolt's jobs on the engine's `ThreadPool`. No 3D world uses it yet. Adapt: nothing.
