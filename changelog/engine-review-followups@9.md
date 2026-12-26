# Review follow-ups: tests that crashed, left state behind or depended on the machine's speed

- Version: 1.42.6
- Entry: engine-review-followups
- Merge: 9
- Date: 2026-12-25
- Bump: patch

## Changed
- Tests only: a missing object fails its case instead of ending the process, a case gives back what it installed also when it stops at a failed check, and the terminal cases no longer depend on how fast the machine starts a program. The task system cases that need worker threads skip in a single-thread build.
