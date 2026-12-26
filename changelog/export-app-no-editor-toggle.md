# Export: an app exported from the editor does not open the editor

- Version: 1.62.2
- Entry: export-app-no-editor-toggle
- Date: 2026-12-26
- Bump: patch

## Changed
- Ctrl+Shift+E does nothing in an app that the editor exported. An app exported before keeps the switch until it is exported again; `--editor` on the command line still opens the editor.
