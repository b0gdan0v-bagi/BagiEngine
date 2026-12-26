# Commands and playing

## The editor's commands
<!-- keywords: editor_commands, editor_command, command row, menu, palette, hotkey, run a command -->

Menus, toolbar, search and hotkeys run one row table. `editor_commands()` lists its groups; `editor_commands(group="view")` or `(query="pool strings")` lists rows (id, label), at most 50; `editor_commands(id="view.poolStrings")` reads one: its argument, chord, `enabled` and panel. `file.quit`, `file.restart`, `mode.toggle` and opening a project end the editor (`format`, "Quit and restart").

`editor_command(id, argument)` runs a row as a click does and answers after the frame. `ran` means sent, not changed: read `editor_state`, `scene_tree` or `status`. The argument is a string, or a number for a number row. `sceneEditor.selectNode` selects a node by path.

`editor_commands(id=...)` lists the `inputs` of the row's panel: set them first with `editor_panel_set` (topic `panels`). A button works only while its panel is open, else `panel_closed`: run the `view.*` row the message names first. `enabled` does not know a button its panel disabled.

## Long rows
<!-- keywords: long row, export, started, job, job_status, job_cancel, artgen, progress -->

Over frames: `export.start`, `export.check`, `artgen.run` with `generate`, `artgen.setup` with `install` or `start`, `project.fetch`. `editor_command` answers `started: true`, `watch` (progress) and, when the panel took it, `job`; no `job`: refused (a run is going), see `watch`. `export.check` and `project.fetch` make none: for the latter read `projects.status` until `projects.ready` names the folder. `artgen_generate`: topic `art`. `editor_commands(id="export.start")`: `available`, else `unavailable` says why.

Follow the job with `job_status(id, wait=30)`, never without `wait`; `job_cancel(id)` cancels. An export lands in `result.folder` (a project's: in `dist/`).

## Where the context is
<!-- keywords: context, selection, viewport, recent errors, editor state, what the person means -->

The selection: `editor_selection`. The picture: `viewport_screenshot`. Recent errors: `log_since(mark=0, level="error")`, or a mark of `log_mark`. `editor_state` (unsaved changes), `editor_panels()` (open panels), `status`.

## Playing
<!-- keywords: play, step, status, screenshot, speed up, log, stop, run the app -->

`play()` starts the app from the edited scenes. A data project runs the open scene (`scene.open` the start one), a C++ app its own. It runs between calls: `play(paused=true)` holds it (`stop` releases it), and `step(frames=30)` runs exactly its frames (at most 1800 a call). A longer run: `editor_command("play.timeScale", argument=4)` while it plays (0.05 to 8; `stop` sets 1). Press with `ui_click(name)`, `click_at(x, y, space="scene")`, `scene_click(node)` (3D), `drag_at`, `key_down(key)` then `key_up(key)`, `mouse_move(dx=200, dy=0)`, `input_action`; type with `ui_type(name, text)`. Play through with `input_play`, not by teleporting. Look: `status()`, `ui_tree()` (layout `issues`), `screenshot()` (the window; `viewport_screenshot()` the app alone, `scene_pick` a point of it), `audio_state()` (sounds), `log_since(mark)` after a `log_mark()`. `stop()` restores the scenes. If `status` already says `Play`, the person is playing: leave it.
