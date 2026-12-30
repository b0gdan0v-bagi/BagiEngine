# engine.log of a running app is up to date, Back asks about typed text, and a floating Viewport docks back

- Version: 1.117.0
- Entry: followups-editor-shell
- Date: 2026-12-30
- Bump: minor

## Added
- `CommandLine::GetStartFolder()`: the working folder the program was started in, for the relative paths of its arguments.
- `Utf8::IsContinuation()` and `Utf8::BreaksLine()`.

## Changed
- The log sinks are flushed once a frame or idle pass, so `engine.log` holds every line of a running app; before, the last lines stayed in a buffer until the exit.
- Back in the editor (a phone's button) asks about text typed into a field and not applied yet, instead of leaving without a word.
- The floating Viewport can be dragged back to its place, and a reset of the panels gives a window that stood in a column a size and place of its own.
- The Save button also follows an edit that ends with Tab.
- On a web page and a phone the Todo tab, MCP and the state dumps say their own reason for being off.
- The particle editor says why a node made at run time takes no preset.
- `editor_command`: the start line it gives holds absolute folders, an `argument` of `null` counts as none, and a call that still waits when the editor leaves ends with `not_editor`.
- The view of agent changes says that a file was made, rewritten or deleted.
- The editor no longer renames the windows `Config Editor` and `Sprite Library` of a layout saved by an old version: in such a layout the two panels open as windows of their own and are docked by hand once.
