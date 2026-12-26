# Editor MCP: an agent does what a person does: projects, new files, restart, hotkeys

- Version: 1.10.0
- Entry: agent-person-parity
- Date: 2026-12-23
- Bump: minor

## Added
- `editor_command` runs `file.quit`, `file.restart`, `mode.toggle`, `project.open` and `project.new.create` for an agent. Over unsaved edits they answer `unsaved_changes` unless `discard` is true, and the answer says what ends and how to connect again.
- A restarted editor keeps its port and the tokens of its MCP clients.
- `doc_open` with `create` makes a bindings document, a screen or a config; `context` and `formulas` of a bindings document are read and put.
- An agent rebinds a hotkey with the chord in the argument of `preferences.rebind`.
- `ContentDocumentSource::Create()` and `ContentDocument::WriteValue()`, both with a default, and `EndEditorRequestEvent`.

## Changed
- What an agent may not run is only what belongs to the person: accounts, tokens, the terminal, the program that opens files, paid providers and the self-update of the editor.
- A write of `editor_panel_set` reaches the field that has the keyboard.
