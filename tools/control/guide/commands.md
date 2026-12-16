# Commands and playing

## The editor's commands

The menus, the toolbar, the palette and the hotkeys run rows of one table. `editor_commands()` lists its groups; `editor_commands(group="view")` or `editor_commands(query="pool strings")` lists rows (id, label), at most 50; `editor_commands(id="view.poolStrings")` reads one: its argument, chord, `enabled` and its panel. A row that is the person's alone (quitting, opening a project, rebinding keys) is not listed.

`editor_command(id, argument)` runs a row as a click does and answers after the frame. `ran` means it was sent, not that anything changed: read the effect with `editor_state`, `scene_tree` or `status`. The argument is a string, or a number for a number row; a row with a fixed set of texts lists them as `values`.

`editor_commands(id=...)` also lists the `inputs` of the row's panel: set them first, with `editor_panel_set` (topic `panels`). A button of a panel works only while the panel is open: a closed one is `panel_closed`. Run the `view.*` row the message names first; the editor never opens a panel for you, since that changes the layout the person sees. A button its panel disables by its own state is not known to `enabled`.

## Playing

`play()` starts the game from the scenes being edited; the scene cannot be saved while it plays. `step(frames=30)` lets it run (a few hundred frames at most). Then look: `status()`, `ui_tree()` (canvases and elements with `rect`, `outputRect`, `text`, `action`, `disabled` and layout `issues`), `screenshot()` (the whole window; `viewport_screenshot()` is the game alone), `log_since(mark)` after a `log_mark()`. `stop()` brings the scenes back as they were. When `status` already says `Play` the person is playing: leave it.
