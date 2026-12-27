# Tests: no Python test or smoke passes or fails by how long something took

- Version: 1.83.2
- Entry: smokes-wall-clock
- Date: 2026-12-27
- Bump: patch

## Changed
- The Python tests of the tools and the smokes over a real program wait for an event or a condition, or count frames; a time limit is there only to end a hang. `.claude/rules/tests-module.md` holds them to the same rule as the gtest cases.
- Checks that only measured time, or that a gtest case already covers on a clock of its own, are gone: the `--frames=always` run and the paused step of the frames smoke, and the client that holds an app with `--idle-exit`.
- `BagiPlayerWindowsProjectSmoke` and `BagiDemoWindowsPlaySmoke` read the app's stderr and close the window once the app has shown what they wait for.
