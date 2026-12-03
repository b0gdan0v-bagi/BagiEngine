# build-project.md: the standalone headers command lacks --exclude tests/RmlUiHost that the ctest has

- Version: 0.31.23
- Entry: check-headers-doc-rmluihost-tests
- Date: 2026-11-30
- Bump: patch

## Changed
- The "Standalone headers" command of `.claude/rules/build-project.md` excludes `tests/RmlUiHost` beside `src/Modules/RmlUiHost`, as the ctest `BagiHeadersStandalone` does in a build without `ENGINE_UI_RMLUI`; run by hand it no longer fails on `RmlUiScreens.h`. Adapt: nothing.
