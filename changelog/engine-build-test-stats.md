# No history of C++ builds and ctest runs: slow targets, cache misses and flaky tests are invisible

- Version: 0.45.26
- Entry: engine-build-test-stats
- Date: 2026-12-10
- Bump: patch

## Added
- `tools/runlog/runlog.py build|test`: runs a preset's build or ctest exactly as before and records the run in the todo store (the slowest compile and link steps from `.ninja_log`, full or incremental, ccache hits, configure time; every gtest case and ctest entry with its time and result from the junit output), sent detached so the command does not wait. `--save-json` writes the record instead of sending it. The `build` skill and `build-project.md` name it. Adapt: nothing; a game may call it the same way for its own presets.
