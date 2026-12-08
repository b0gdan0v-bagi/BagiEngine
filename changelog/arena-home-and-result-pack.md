# Arena runner: runs live in ~/.bagi-ci/arena, and a run has a small result pack to take to another machine

- Version: 0.40.0
- Entry: arena-home-and-result-pack
- Date: 2026-12-07
- Bump: minor

## Added
- `arena.py pack <run>` writes the run's result pack into `<run>/pack/` and prints that folder: the report, `run.json`, the journal and the log gzipped, the task file and the seeds the run took in the format of a `seedRanges` file; no copy of the program, the adapter or `files/`. It can be taken of a run that still plays, and the same run state gives the same bytes. Nothing reads its ranges back.

## Breaking
- The default home of the arena's runs is `~/.bagi-ci/arena` (beside the CI daemon), no longer `~/.claude/arena`; `BAGI_ARENA_HOME` still overrides. Adapt: with no run live and before the first `start` with this runner, move the old runs: `mkdir -p ~/.bagi-ci && mv ~/.claude/arena ~/.bagi-ci/arena` (PowerShell: `mkdir -Force $HOME\.bagi-ci; Move-Item $HOME\.claude\arena $HOME\.bagi-ci\arena`); a checkout with an older engine keeps the old home, so start no runs from it after the move.
