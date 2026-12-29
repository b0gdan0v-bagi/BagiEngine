# A new scene takes the default view size, a refused scene reload changes nothing

- Version: 1.97.2
- Entry: scene-catalog-size
- Date: 2026-12-29
- Bump: patch

## Changed
- The editor's New Scene (`scene.new`, `MakeNewScene`) takes the `viewWidth` and `viewHeight` of the scene it is modelled on. While a view variant was shown, the new scene was saved with the size of that variant.
- `ReloadScenesFromConfig()` that is refused because the file gives no scene leaves the node-file images as they were. Before, a node file changed by the same restore was no longer taken over into the open scenes, and a later save could write the old values as overrides.
