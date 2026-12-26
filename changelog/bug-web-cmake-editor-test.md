# Tests: the web tools' tests run in the default ctest

- Version: 1.33.1
- Entry: bug-web-cmake-editor-test
- Date: 2026-12-24
- Bump: patch

## Changed
- `ctest --preset <p>` of the engine runs the tests of `tools/web` as `BagiWebToolsScript`; the cases that need cmake, ninja, node or a browser skip without it.
