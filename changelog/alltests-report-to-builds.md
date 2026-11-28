# alltests: the tests state of a commit shows on BagiTodo's page Builds

- Version: 0.31.14
- Entry: alltests-report-to-builds
- Date: 2026-11-28
- Bump: patch

## Added
- `tools/alltests/alltests.py` reports the state of its commit's tests to the todo store (`todo.py tests report <sha> --state running|green|red --detail ...`): `running` once it holds the lock, `green` with the count or `red` with the failed names at the end, `red` with the error when it stops after `running`. `tools/mobile/apk_target.py` reports a result it finds recorded, so a build of a commit tested before shows its badge. A report the store does not take (no store, an older CLI without `tests`) is one log line and changes neither the run nor the build. Adapt: nothing.
