# Editor: a headless or agent run without BAGI_EDITOR_DIR overwrites the user's own editor files

- Version: 0.35.1
- Entry: editor-headless-user-folder
- Date: 2026-12-04
- Bump: patch

## Added
- `IMainWindow::IsUnattended()`: true for a headless window and for one started with `--hidden-window`.
- The editor keeps the previous text of a layout file it replaces: `workspaces.json.bak` (once per editor session) and `layouts/<name>.ini.bak`.

## Changed
- A headless or hidden-window editor without `BAGI_EDITOR_DIR` works in a temporary folder of its own, removed at a clean exit, and starts with the default preferences, hotkeys and layouts: it neither reads nor writes the person's editor folder. A tool that wants to keep the files of such a run sets `BAGI_EDITOR_DIR`.
- A headless or hidden-window run neither reads nor writes `config/imgui.ini`, with or without `BAGI_EDITOR_DIR`.
