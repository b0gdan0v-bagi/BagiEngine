# EffectsHostileTest fails on a second run in the same process (--gtest_repeat=2)

- Version: 0.33.6
- Entry: data-values-hostile-test-repeat
- Date: 2026-12-02
- Bump: patch

## Changed
- `EffectsHostileTest` passes under `--gtest_repeat`: it counts the texts that compiled, not the growth of the process-wide `ProgramPool`.
