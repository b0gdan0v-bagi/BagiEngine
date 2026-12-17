# macOS: the demo's editor app gets its own bundle id, so the site takes demo-macos (422)

- Version: 0.52.9
- Entry: macos-demo-editor-bundle-id
- Date: 2026-12-17
- Bump: patch

## Changed
- The editor app built for the target `BagiDemo` (`export.py build --target BagiDemo --app`) has `CFBundleIdentifier` `dev.bagi.demoeditor` instead of the plain editor's `dev.bagiengine.editor`, the id the site's page `demo-macos` checks; the plain editor and game apps (`game_bundle_id`) keep theirs. A target gets its own id from `EDITOR_BUNDLE_IDS` in `tools/export/package_app.py`. Adapt: nothing; a game's own editor app can be added to that table.
