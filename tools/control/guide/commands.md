# Commands and playing

## The editor's commands
<!-- keywords: editor_commands, editor_command, command row, menu, palette, hotkey, run a command -->

The menus, the toolbar, the palette and the hotkeys run rows of one table. `editor_commands()` lists its groups; `editor_commands(group="view")` or `editor_commands(query="pool strings")` lists rows (id, label), at most 50; `editor_commands(id="view.poolStrings")` reads one: its argument, chord, `enabled` and its panel. A row that is the person's alone (quitting, opening a project, rebinding keys) is not listed.

`editor_command(id, argument)` runs a row as a click does and answers after the frame. `ran` means it was sent, not that anything changed: read the effect with `editor_state`, `scene_tree` or `status`. The argument is a string, or a number for a number row; a row with a fixed set of texts lists them as `values`.

`editor_commands(id=...)` also lists the `inputs` of the row's panel: set them first, with `editor_panel_set` (topic `panels`). A button of a panel works only while the panel is open: a closed one is `panel_closed`. Run the `view.*` row the message names first; the editor never opens a panel for you, since that changes the layout the person sees. A button its panel disables by its own state is not known to `enabled`.

## Long rows
<!-- keywords: long row, export, started, watch, artgen, progress -->

Exporting and generating run for many frames: `export.start`, `export.check`, `artgen.run` with `generate`, `artgen.setup` with `install` or `start`. `editor_command` answers `started: true` and `watch`, the values of the panel's progress fields after the frame (`export.canCancel` true, `art.run.state`), so it shows whether the panel took the command; `ran` stays true. `editor_commands(id=...)` lists the same binds as `watch`. Follow with `editor_panels(id, bind)`, or with `since` (topic `panels`) to wait a few frames; stop it with the panel's own cancel row.

## Where the context is
<!-- keywords: context, selection, viewport, recent errors, editor state, what the person means -->

Ask for what you need, one call, never all of these. The selection: `editor_selection`. The Viewport's picture: `viewport_screenshot`. Recent errors: `log_since(mark=0, level="error")`, or a mark of `log_mark` taken before a run. The editor's state: `editor_state` (unsaved changes), `editor_panels()` (the open panels) and `status`.

## Playing
<!-- keywords: play, step, status, screenshot, ui_tree, log, stop, run the game -->

`play()` starts the game from the scenes being edited; the scene cannot be saved while it plays. `step(frames=30)` lets it run (a few hundred frames at most). Then look: `status()`, `ui_tree()` (canvases and elements with `rect`, `outputRect`, `text`, `action`, `disabled` and layout `issues`), `screenshot()` (the whole window; `viewport_screenshot()` is the game alone), `log_since(mark)` after a `log_mark()`. `stop()` brings the scenes back as they were. When `status` already says `Play` the person is playing: leave it.
