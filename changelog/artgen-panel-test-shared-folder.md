# Tests: the art generation tests no longer share a folder between parallel runs

- Version: 1.70.1
- Entry: artgen-panel-test-shared-folder
- Date: 2026-12-26
- Bump: patch

## Changed
- The tests of the art generation session and panel use a temporary folder each. They wrote into one relative folder below the build folder, so two shards that ran at once could fail on each other's files.
