# Playing and testing

## Time and pictures

- On the manual clock an action changes the state at once, but the scene, an animation and the picture follow only after a step: step(frames=60), then screenshot().
- status() says which mode runs (`runMode`). In the editor the screenshot is the whole editor window, also while the app plays there.
- set_window changes the size and the density of a headless window, for a phone or a notch.

## Input

- ui_tree() lists the canvases and elements of the scene with their rects, texts and actions, and the layout `issues`. ui_click(name) presses a button, toggle or slider like a person (`canvas` when several share the name); then step and read again. ui_type types into a text field. The open windows and the pop-ups that wait are in `windows` of ui_tree; ui_back() presses Back as a phone does, which closes the top one.
- click_at(x, y) clicks a point for a scene object, scene_click(node) a 3D node.
- key_down(key) holds a key (an SDL scancode name) until key_up; input_action(name) presses or holds an action, or sets an axis, of InputActions with no key; mouse_move(dx, dy) turns a mouse look. input_state() lists the map and what is held; step, then read what the app did.

## An app with rules

A C++ app that has state and actions: get_state, list_actions, perform_action with one listed action unchanged, reset, set_state. A data-only app has no state or actions and answers `not_controllable`: drive it with ui_click. Its reset works: the run starts again, with the scene it started on, its nodes, script state and UI variables as at the start. call_method and get_property reach reflected objects of the running app.

## Long runs

batch makes many calls in one request. run_until runs frames until a condition holds, instead of reading the state in a loop.

## Was it clean

log_mark() before a run, log_since(mark) after it: a clean run is `errors: 0` and `dropped: 0`. status() has the totals, app_log() the program's last lines when it fails. script_log() holds what scripts printed and their errors; log_since keeps warnings and errors only.

## Return to a moment

state_dump(path) writes the moment of the running app to a file ending in `.state.xml`: the scenes with the nodes made while playing, the clock, the UI variables and the windows. state_load(path) puts the running app back to it and the app goes on from there: dump ahead of what you want to try more than once, and load before each try. Physics velocities, animation times, what a script's `save` gives, `math.random` and what the app saves itself come back too. The `unsaved` rows of both answers name what does not, such as particles, physics solver state and a script without `save` and `restore`, so check what you depend on after a load. Only the build and the app that wrote a dump read it.

## Keep a bug as a test

record_start(path) right after launch_app (or `record` of launch_app) and record_stop() at the end: the file replays from a fresh start of the app. image_diff compares two pictures, a file or the word `screen`.
