# One list of GPU tests for Vulkan, SDL GPU, WebGL and WebGPU

- Version: 1.90.8
- Entry: gpu-tests-one-list
- Date: 2026-12-28
- Bump: patch

## Changed
- The tests every GPU backend must pass are listed once, in `tests/Common/GpuCases/`, so a case can no longer be missing for one backend. What a backend does not hold yet is skipped by a named function of `GpuTestBackend.h`. Nothing changes for an app.
