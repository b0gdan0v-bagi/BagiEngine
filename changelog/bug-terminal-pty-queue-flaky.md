# Terminal: queueing input no longer waits for the terminal

- Version: 1.33.2
- Entry: bug-terminal-pty-queue-flaky
- Date: 2026-12-24
- Bump: patch

## Changed
- `PtyProcess::Write()` no longer waits while the process's thread writes the queued input to the terminal: that thread writes from a copy, outside the lock.
