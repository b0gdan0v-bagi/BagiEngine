# Site: only the demo's editor app is published; the plain editor app with File > New game has no download and the demo does not point to it

- Version: 0.53.3
- Entry: demo-editor-plain-editor-download
- Date: 2026-12-18
- Bump: patch

## Added
- The pipeline `editor` in `pipelines.toml` builds the plain editor app (BagiPlayer) and publishes it to the site page `editor-macos` after the owner's try gate; a contract test holds it.

## Changed
- `tools/CLAUDE.md` and `tools/export/CLAUDE.md` name the two editor downloads and their pipelines.
