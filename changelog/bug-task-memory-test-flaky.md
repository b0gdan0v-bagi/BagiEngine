# Tests: the task memory tests no longer fail at random

- Version: 1.42.4
- Entry: bug-task-memory-test-flaky
- Date: 2026-12-25
- Bump: patch

## Changed
- `TaskMemoryTest` waits for the task workers before it takes its starting block count; before, a task of an earlier test that was freed late made a case fail now and then. The engine itself is unchanged.
