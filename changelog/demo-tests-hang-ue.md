# Tests: DemoTests processes hang in state UE after a run in a worker and cannot be killed

- Version: 0.45.17
- Entry: demo-tests-hang-ue
- Date: 2026-12-09
- Bump: patch

## Added
- `CI/scripts/stuck_processes.py`: lists the processes stuck in state UE/UNE (uninterruptible, cannot be killed; only a reboot clears them).
- `CI/scripts/run_ctest.py`: runs ctest with a deadline, kills its whole process group when it passes and names the children that stay stuck.
