# Tests: the full test run checks allocations too

- Version: 1.42.7
- Entry: alltests-profile-preset
- Date: 2026-12-25
- Bump: patch

## Changed
- On macOS a full run of `tools/alltests` builds and tests `macos-profile` beside `macos-debug`, and is green only when both are; an app without that test preset runs as before. The filed entries name the preset a test failed in. Adapt: a result recorded before this version no longer counts for a deploy or a publish, so the next one needs a new full run.
- `BagiEditorAppSmoke` and `BagiEditorFlatAppSmoke` pass again; they failed since 1.42.5.
