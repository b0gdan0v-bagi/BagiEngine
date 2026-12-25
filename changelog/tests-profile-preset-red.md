# Tests: ctest passes in the profile preset, which counts allocations

- Version: 1.42.5
- Entry: tests-profile-preset-red
- Date: 2026-12-25
- Bump: patch

## Changed
- `ctest --preset macos-profile` passes: a test that needs the editor skips in a build without it and says why. `BagiPlayerControlSmoke` names each editor session it leaves out, and checks the migration of an older project without the editor too.
