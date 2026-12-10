# Perf: the tests benchmark engine-tests crashes, BagiEngineTests run from the repository root cannot find the sample model

- Version: 0.45.28
- Entry: perf-engine-tests-cwd-crash
- Date: 2026-12-10
- Bump: patch

## Added
- A benchmark of the perf set may name `cwd`, the folder its command runs in (the placeholders apply, and the new `{build}` is the preset's build folder); without it the command runs in the root as before. Adapt: a game's benchmark that runs a test binary reading its files from `__FILE__` sets `"cwd": "{build}"`.

## Changed
- The benchmark `engine-tests` (`/perf tests`) runs `BagiEngineTests` in `build/<preset>`, as ctest does, and measures again; before, the model tests found no sample there and the process crashed. `AnimatorComponentTest` and `ModelAnimatorTest` fail at a missing sample instead of crashing. Adapt: nothing.
