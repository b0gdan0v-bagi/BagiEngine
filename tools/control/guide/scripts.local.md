## Working on a script

The roots, global events and components differ from app to app. With a program running, `script_guide()` answers the index of this app's API, and `script_guide(type="TransformComponent")` gives the fields and the methods of one type and of its ancestors. Do not guess a name.

The loop of work, in a program started with `launch_app(..., editor=True)`:

1. `script_write` the file under `assets/` and read `error` of the answer.
2. `scene_add_component` a `ScriptComponent` on the node, `scene_set` its field `script` to the path (`index` of the answer names it among several), and save the scene with `scene_save`.
3. `play()` and `step(frames=2)`, then drive the app as a player does, with `ui_click`, `key_down` / `key_up` or `input_action`, and `step`.
4. Read `script_log()` for what the script printed and its errors, and `scene_get` the field `error` of the component before `stop()`, which takes it back.
5. `stop()`, correct the text and write it again. A file you changed with your own file tool is read again by `script_reload`.

## Errors of a script

A refused engine call reads `path:line: code: message`, with the codes of the control API (guide("errors") lists them). `not_found` on a member means the type has no such member: ask `script_guide` for its names.
