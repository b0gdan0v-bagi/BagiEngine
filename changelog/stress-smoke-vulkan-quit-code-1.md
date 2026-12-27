# Tests: a killed app is reported as killed, with its threads, and the stress smoke runs per backend

- Version: 1.80.0
- Entry: stress-smoke-vulkan-quit-code-1
- Date: 2026-12-26
- Bump: minor

## Added
- `be_add_app_control_tests` takes `NAME_SUFFIX`, `TIMEOUT` and `ARGS`, so a long smoke script is registered in parts. An app that passes none keeps its entry as it was.
- `tools/control/process_stacks.py`: the stacks of the threads of a running app, also by hand on a pid. `AppProcess.exit_report()` tells a kill after the time limit from an exit code of the app's own and carries those stacks.

## Changed
- The stress smoke is one ctest entry per backend, `BagiStressControlSmoke.<backend>`; the headless part keeps the old name. An entry whose backend the machine lacks is skipped, and `alltests` stays green on it.
