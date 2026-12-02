# BagiEngineTests does not link in macos-profile: DocumentControlNodeFileTest needs the editor and is not in the editor-only list

- Version: 0.33.3
- Entry: engine-tests-profile-link
- Date: 2026-12-02
- Bump: patch

## Changed
- `BagiEngineTests` links in a build without the editor (`macos-profile`), so its allocation cases run again.
- The tests that need the editor are no longer listed by hand: `tests/CMakeLists.txt` leaves out every test that includes an editor header, and the editor's folders of `src/Widgets` are named once, in `BE_EDITOR_WIDGET_FOLDERS` (`cmake/BagiEngine.cmake`).
