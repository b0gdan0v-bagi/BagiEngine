# No sweeper of old build folders: build/<preset> of checkouts, workers, games and caches grow without bound

- Version: 0.45.15
- Entry: stale-build-sweeper
- Date: 2026-12-09
- Bump: patch

## Added
- `tools/sweep/build_sweep.py` lists the `build/<preset>` folders of the engine, its worker folders, the games and their `engine/` with size, last use and verdict (dry run by default); `--apply` removes those unused for N days (14) or configured with a toolchain or source folder that no longer exists, keeps the default preset and busy folders, and prunes stale worktree registrations (`tools/sweep/CLAUDE.md`). Adapt: nothing; run it on the owner's word.
