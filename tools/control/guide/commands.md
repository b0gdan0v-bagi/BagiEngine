# Commands and playing

## The editor's commands
<!-- keywords: editor_commands, editor_command, command row, menu, palette, hotkey, run a command -->

The menus, the toolbar, the palette and the hotkeys run rows of one table. `editor_commands()` lists its groups; `editor_commands(group="view")` or `editor_commands(query="pool strings")` lists rows (id, label), at most 50; `editor_commands(id="view.poolStrings")` reads one: its argument, chord, `enabled` and its panel. A row that is the person's alone (quitting, opening a project, rebinding keys) is not listed.

`editor_command(id, argument)` runs a row as a click does and answers after the frame. `ran` means it was sent, not that anything changed: read the effect with `editor_state`, `scene_tree` or `status`. The argument is a string, or a number for a number row; a row with a fixed set of texts lists them as `values`.

`editor_commands(id=...)` also lists the `inputs` of the row's panel: set them first, with `editor_panel_set` (topic `panels`). A button of a panel works only while the panel is open: a closed one is `panel_closed`. Run the `view.*` row the message names first; the editor never opens a panel for you, since that changes the layout the person sees. A button its panel disables by its own state is not known to `enabled`.

## Long rows
<!-- keywords: long row, export, started, job, job_status, job_cancel, artgen, progress -->

Exporting and generating run for many frames: `export.start`, `export.check`, `artgen.run` with `generate`, `artgen.setup` with `install` or `start`. `editor_command` answers `started: true`, `watch` (the panel's progress fields after the frame) and, when the panel took the command, `job`, an id; no `job` means it refused (a run is already going) and `watch` says why. `export.check` is no job: it ends in one frame.

Follow the job with `job_status(id, wait=30)`, never without `wait`; `job_cancel(id)` is the panel's Cancel. The person sees the same run in the Export or Generate window and can cancel it there.

## Where the context is
<!-- keywords: context, selection, viewport, recent errors, editor state, what the person means -->

Ask for what you need, one call, never all of these. The selection: `editor_selection`. The Viewport's picture: `viewport_screenshot`. Recent errors: `log_since(mark=0, level="error")`, or a mark of `log_mark` taken before a run. The editor's state: `editor_state` (unsaved changes), `editor_panels()` (the open panels) and `status`.

## Playing
<!-- keywords: play, step, status, screenshot, ui_tree, log, stop, run the game -->

`play()` starts the game from the scenes being edited; no scene save while it plays. A data-only project runs the open scene (`scene.open` the start one to play from the beginning), a C++ game its own. `step(frames=30)` lets it run (a few hundred at most). Press with `ui_click(name)`, and `click_at(x, y)` on a scene object. Look: `status()`, `ui_tree()` (layout `issues`), `screenshot()` (the whole window; `viewport_screenshot()` is the game alone), `log_since(mark)` after a `log_mark()`. `stop()` restores the scenes. When `status` already says `Play` the person is playing: leave it.
