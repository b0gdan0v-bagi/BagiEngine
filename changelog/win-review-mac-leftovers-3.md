# The scene and viewport panels read a text or a list in their conditions, and a null of a viewport capture is left out

- Version: 1.112.1
- Entry: win-review-mac-leftovers-3
- Date: 2026-12-30
- Bump: patch

## Changed
- The `has...` flags of the Scenes, Field Help, Inspector and viewport toolbar panels are gone; a condition names the text or the list itself (`visible="scenes.error"`). Adapt: nothing to do, an app's copy of a panel asset with an old name still works and warns once.
- `viewport_screenshot` reads `null` for `ui`, `node`, `view`, `position` and `target` as a parameter left out. Adapt: nothing to do.
