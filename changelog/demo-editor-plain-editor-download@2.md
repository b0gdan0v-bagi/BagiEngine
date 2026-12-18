# Site: only the demo's editor app is published; the plain editor app with File > New game has no download and the demo does not point to it

- Version: 0.53.8
- Entry: demo-editor-plain-editor-download
- Merge: 2
- Date: 2026-12-18
- Bump: patch

## Added
- The demo editor shows `File > Get the editor to make a game...` (`help.getEditor`) where no project can be made; its agent and the guide name the plain editor's download.

## Changed
- The plain editor app is packaged with the bundle id of its page, `dev.bagi.editor`.
