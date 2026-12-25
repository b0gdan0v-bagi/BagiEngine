# Memory statistics: a pool or arena counted while its slot is reused no longer shows a mix of two

- Version: 1.41.1
- Entry: bug-pool-stats-torn-copy
- Date: 2026-12-25
- Bump: patch

## Changed
- `GetPoolStats()`, `GetArenaStats()` and `memory_stats` could for a moment show one row with the values of two pools or arenas, when one ended and another began during the read. Such a row is left out now.
