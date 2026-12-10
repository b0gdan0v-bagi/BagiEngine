# Tests: ModelAnimatorTest.AnInterruptedFade... left a process hanging for 9 hours in w2

- Version: 0.45.23
- Entry: test-model-animator-hang
- Date: 2026-12-10
- Bump: patch

## Changed
- `tests/BECore/ModelAnimatorTest.cpp`: a bounded test plays a chain of interrupted fades with hostile durations and weights and checks that each interrupt really cuts a running fade; the reported 9-hour hang did not reproduce (debug, asan, tsan, 2000 repeats) and `ModelAnimator` has no unbounded loop, so no engine code changed. Adapt: nothing.
