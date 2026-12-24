## Working on a script
<!-- keywords: script_write, script_read, script_reload, work on a script, test a script -->

The roots, global events and components differ from app to app: `script_guide()` answers the index of this app's API, and `script_guide(type="TransformComponent")` the fields and the methods of one type and of its ancestors. Do not guess a name.

1. `script_write` the file under `assets/` and read `error` of the answer. `script_list` and `script_read` show what is there: read a file before you overwrite it. To change one place of a long file, give that piece as `old` and the new one as `text`.
2. Attach it: `scene_add_component` a `ScriptComponent` on the node, then `scene_set` its field `script` to the path (`index` of the answer names it among several).
3. A written file is on disk at once and `undo` does not take it back. The component and its field are edits of the scene like any other: save them only when the person asks.
4. A script runs only in Play: before it, `script_reload(path)` or `content_validate` shows a syntax error of an attached file, and the component's `error` stays empty. To try it, play it: `play()`, then `step(frames=60)`, and read what it did before you `stop()`, which brings the scenes back as they were (the component's `error` goes with it). What it reads from a key you press with `key_down(key="Right")`, then `step`, then `key_up(key="Right")`; a press of an action is `input_action(name="Jump")`.
5. `script_log()` has what the script printed and its errors; `scene_get` gives the field `error` of the component. Correct the text and write it again; `script_reload` reads a file that changed without you. When `status()` says `Play` before you start, the person is playing: leave it.

A refused engine call reads `path:line: code: message`, with the codes of the control API (guide("errors") lists them). `not_found` on a member means the type has no such member: ask `script_guide` for its names.
