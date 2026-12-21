# Two tests that failed on Windows: the Mat4d inverse and the flat editor app smoke

- Version: 0.65.1
- Entry: alltests-BagiEngineTests-Shard10
- Date: 2026-12-21
- Bump: patch

## Changed
- `Mat4dTest.InverseOfAnIllConditionedMatrixIsAccurateBeyondFloat` no longer depends on whether the compiler contracts to FMA; it failed on Windows. Only the test changed.
- `tools/player/tests/app_smoke.py` (ctest `BagiEditorFlatAppSmoke`) calls `check_new_app`, the name since the rename of game to app.
