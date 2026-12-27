# Tests that passed without checking anything

- Version: 1.87.5
- Entry: tests-false-pass
- Date: 2026-12-27
- Bump: patch

## Added
- `NvmlReader(NvmlLoadFunction)`: a test puts its own loader in place of the NVIDIA driver's library.

## Changed
- Engine tests load their scenes through `LoadTestScenes` (`tests/Common/SceneTestSupport.h`), which fails the case on a misspelt component or attribute.
- An allocation case ends as SKIPPED in a build that counts no allocations, instead of passing.
