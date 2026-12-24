# Child processes: a killed program answers the signal

- Version: 1.33.3
- Entry: bug-child-process-kill-flaky
- Date: 2026-12-24
- Bump: patch

## Changed
- On macOS and Linux a killed `ChildProcess` is ended before the processes it started, so its result is the signal and not an exit code such as 137 of a shell that saw its own child die first.
