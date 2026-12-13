# Jolt Physics (vendored)

Jolt Physics 5.7.0 by Jorrit Rouwe (MIT, `LICENSE`) from https://github.com/jrouwe/JoltPhysics: tag `v5.7.0`, commit `cf16769bb0ede9c45d57d06068ff0689e9702f5c`. Not edited.

- Archive: `https://github.com/jrouwe/JoltPhysics/archive/refs/tags/v5.7.0.tar.gz`, SHA-256 `9a0a405f2375dc4bd9f72486c56e1cbc7794c6a62e42fc48fadea45dfc93dacc`. GitHub may re-pack an archive; compare the files when only the sum differs.
- Taken, byte for byte: `Jolt/` (the whole folder: `Jolt.cmake` lists every file, the shader, compute and `.mm` ones too, though none of them is built) and `LICENSE`. Left out: `Build/`, `Samples/`, `UnitTests/`, `HelloWorld/`, `JoltViewer/`, `PerformanceTest/`, `TestFramework/`, `Docs/`, `Assets/` and the dotfiles.

`CMakeLists.txt` of this folder is the engine's: it includes upstream's `Jolt/Jolt.cmake`, which builds the static target `Jolt`, and not upstream's `Build/CMakeLists.txt`, which sets global flags, configurations and a static MSVC runtime for its whole directory. The include root is this folder, so `#include <Jolt/Jolt.h>` works. There is no `CLAUDE.md` anywhere under this folder: the check scripts tell a vendored module by that. The engine's side is `src/Modules/Physics/src/Physics/Jolt/`.

## Pinned options

Every variable `Jolt.cmake` reads is an option of upstream's `Build/CMakeLists.txt`, so the wrapper sets each one.

| Option | Value | Why |
|--------|-------|-----|
| `JPH_BUILD_SHARED_LIBS`, `BUILD_SHARED_LIBS` | OFF | static; SDL_image leaves `BUILD_SHARED_LIBS` ON in the cache |
| `DOUBLE_PRECISION` | OFF | changes the ABI of the headers |
| `OBJECT_LAYER_BITS` | 16 | 65535 object layers; changes the ABI of the headers |
| `CROSS_PLATFORM_DETERMINISTIC` | ON | the determinism contract of the engine; drops FMA and defines `JPH_CROSS_PLATFORM_DETERMINISTIC` for every includer |
| `USE_SSE4_1`, `USE_SSE4_2`, `USE_AVX`, `USE_AVX2`, `USE_AVX512`, `USE_LZCNT`, `USE_TZCNT`, `USE_F16C`, `USE_FMADD`, `USE_WASM_SIMD` | OFF | the PCH of `BECoreModule` is reused by every module and Clang rejects a translation unit with other target features; Jolt hands its `-m` flags to every includer. x86 stays at SSE2, the web page runs scalar Jolt, arm64 has no flags |
| `ENABLE_OBJECT_STREAM` | OFF | the engine has its own serialization |
| `JPH_USE_DX12`, `JPH_USE_VK`, `JPH_USE_MTL`, `JPH_USE_CPU_COMPUTE` | OFF | GPU soft bodies; nothing needs them (`JPH_USE_VK` would look for the Vulkan SDK) |
| `PROFILER_IN_DEBUG_AND_RELEASE`, `PROFILER_IN_DISTRIBUTION` | OFF | the engine's profiler is its own |
| `DEBUG_RENDERER_IN_DISTRIBUTION` | ON | the debug draw needs `JPH_DEBUG_RENDERER` in every build type |
| `USE_ASSERTS` | ON in `Debug` and `RelWithDebInfo` | as Box2D's assertions; `JPH_DEBUG` comes with the `Debug` configuration |
| `DISABLE_CUSTOM_ALLOCATOR` | OFF | the engine puts the allocator on its own |
| `GENERATE_DEBUG_SYMBOLS`, `FLOATING_POINT_EXCEPTIONS_ENABLED`, `JPH_USE_WASM64`, `TRACK_BROADPHASE_STATS`, `TRACK_NARROWPHASE_STATS`, `JPH_TRACK_SIMULATION_STATS` | OFF | not needed |

The wrapper adds `-fno-exceptions` (`/EHs-c-` on MSVC) and `BE_DETERMINISTIC_FLOAT_OPTION` (`-ffp-contract=off`) to the library and no `-fno-rtti`: `JoltJobSystem` derives from a Jolt class and the engine compiles with RTTI. `Jolt.cmake` makes a PCH of `Jolt.h`; `cmake/BagiEngine.cmake` switches it off where ccache shares objects between checkouts.

## Platforms

Only macOS was built when this was vendored; the rest is written by reading `Jolt.cmake`.

- Web: not built here. Jolt is compiled with the global `-pthread` of a threaded page (`BagiPlatformOptions.cmake` puts it into `CMAKE_CXX_FLAGS` before the vendored libraries, so the atomics match); the single-thread page has none and `JobSystemThreadPool.cpp` is never linked, because nothing references it.
- Android: not built here. `CMAKE_SYSTEM_PROCESSOR` is `aarch64`: NEON, no flag.
- Windows (x86-64): with clang and clang-cl the x86 branch with every `USE_*` OFF adds `-msse2` and `-mfpmath=sse` as `PUBLIC` options, and the PCH rejects them in an includer ("compiled with the target feature '+sse2' but the AST file was not"), so the wrapper removes them from `Jolt`'s interface as it removes `-pthread`; Jolt's own sources keep them, and they are the x86-64 baseline anyway. `-pthread` is skipped. With MSVC `cl` the float option is `/fp:precise`, and `Core.h` of this tag does not read `__cplusplus`, so `/Zc:__cplusplus` is not needed.

## Update

Replace `Jolt/` and `LICENSE` with the same files of the new tag and edit nothing in them. Then read the diff of upstream's `Build/CMakeLists.txt` and `Jolt/Jolt.cmake` for new options the wrapper has to pin, update this file and the row in `THIRD_PARTY_NOTICES.md`, and follow "A new Jolt tag" of `src/Modules/Physics/src/Physics/Jolt/CLAUDE.md`.
