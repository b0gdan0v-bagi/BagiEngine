# Web editor: its own settings are kept and leaving with unsaved edits asks first

- Version: 0.49.5
- Entry: web-editor-settings-kept
- Date: 2026-12-12
- Bump: patch

## Added
- A browser editor page keeps preferences, hotkeys, workspaces, layouts and `imgui.ini` per game and page, across reloads.
- The browser asks before the page is closed, reloaded or left while there are unsaved edits.
- `WebEditorFilesDirectory()` (`BECore/FileSystem/EditLayer.h`).
