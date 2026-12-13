# PhysicsModule builds on x86-64 with the BECore PCH

- Version: 0.49.2
- Entry: jolt-sse2-pch-mismatch-x64
- Date: 2026-12-12
- Bump: patch

## Changed
- The Jolt wrapper removes `-msse2` and `-mfpmath=sse` from `Jolt`'s interface options beside `-pthread`, so a module that includes Jolt and reuses the `BECoreModule` precompiled header compiles on x86-64 clang (Windows, Linux x64); Jolt's own sources keep both flags. Adapt: nothing.
