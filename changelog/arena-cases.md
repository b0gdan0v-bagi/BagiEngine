# Arena: runs on named and grid cases

- Version: 1.18.0
- Entry: arena-cases
- Date: 2026-12-23
- Bump: minor

## Added
- The arena can play participants on deterministic cases in place of random seeds: a kind returns them from `cases(task)` and plays each with `context.play_case`.
- The kind `sweep`: named cases or a grid of parameters, with a report row per case and player and, with a `reference`, the difference from it. A game turns it on with `sweeps = True` in its adapter, handles `call.case` in `command` and `read`, and writes its schema again with `arena.py schema`.
