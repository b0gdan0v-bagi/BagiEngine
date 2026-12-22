# What this server cannot do

When the person asks for one of these, say so and say what they do themselves. Do not look for another tool that might do it.

## Files, scenes and projects
<!-- keywords: cannot, limits, import, new file, project, quit -->

- A file of this machine comes into the assets with `asset_import` (topic `content`, recipe "Bring a file in"): a picture, sound, font or model (a `.glb` is read by the engine's import first, `model_check` checks one without importing), never a replacement of a file; `asset_delete` removes a file of the app's `assets/` that nothing uses, and only one you made or were asked to remove. Another kind of file, and a file you do not have a path to, is the person's: ask them.
- No creating a screen or a config from nothing: doc_open edits only a file that exists. Make the nodes of the scene instead, or ask the person to create the file. A node file only from a node of the scene (`sceneEditor.newNodeFile`, topic `nodefiles`).
- No new project, no quitting the editor and no opening another project: those rows are the person's.
- The demo's editor app has no projects at all: nothing to make, open or export (`editor_commands(id="project.new")` says `available: false`). What is saved goes to this editor's own local folder for this engine version only, and an update starts again from the shipped content, so tell the person when they want to keep a result. An app of their own is made in the plain BagiEngine editor, a separate program: its Mac app is at https://engine.bagiz.dev/editor-macos/ for approved accounts of that site, and the demo editor's File, Get the editor to make an app... opens that page.
- The manifest is a document (`doc_open(path="project.xml")`, topic `format`): its name, start scene and description, not the stamped versions, and not under `--content-overlay`. A bindings document that exists takes rules (topic `bindings`); none creates one, but you can point a `BindingsComponent` at it.

## The running app
<!-- keywords: click, type, press, play, cannot, app input, hear, sound -->

- You can play(), step(), ui_click(), ui_back(), ui_type(), click_at(), drag_at(), scene_click(), key_down(), input_action(), ui_tree(), screenshot(), audio_state() and log_since(): you click and drag in the running app, type into its text fields, press its keys and actions, see it, read what it played and read its log.
- You cannot hear a sound: audio_state() says which clip and bus were asked for; ask the person to judge how it sounds.

## No 3D picture in a headless editor
<!-- keywords: headless, 3d not drawn, renderer, black viewport, draws3D, hidden window -->

- A headless editor draws no 3D: `status()` says `draws3D: false`, and `play()`, `screenshot()` and `viewport_screenshot()` carry a `note` while the scene shows a mesh, a model or particles. The log error `cannot draw in 3D` says the same. The empty picture is no fault of the scene: do not change the camera or the materials to repair it.
- What you can still check: the values (`scene_get`), clicks (`scene_click`, `scene_pick`), scripts, 2D, UI and `log_since()`.
- For the 3D picture the person restarts the editor with a window on the GPU: the usual way, or with `--control --control-port=0 --hidden-window --backend=vulkan` in place of `--headless`, which shows nothing on their screen. Ask them: you cannot restart it.

## Making and changing things
<!-- keywords: generate art, picture, new component, action, app state, c++, script input -->

- No tool generates a picture or a sound. The Generate panel's rows (`editor_commands(group="artgen")`) work through a service the person sets up; ask the person whether to use it.
- No new component type, action or app state for a client: that is C++. A data-only app gets its rules from bindings and scripts, a C++ app from its own code (topic `start`, recipe "Which app is open").
- A script hears a key or a gamepad only as an action or axis of `config/InputActions.xml` (topic `scripts`, recipe "Keyboard input"), never a raw key or a swipe.
