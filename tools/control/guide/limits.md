# What this server cannot do

What a person can do in the editor and the app you can too, but for what this page names. When they ask for one of these, say so and say what they do themselves. Do not look for another tool that might do it.

## The person's alone
<!-- keywords: cannot, limits, sign in, token, terminal, update, money -->

- Signing in, anything that spends their money (a provider that charges), issuing and revoking tokens (so stopping the MCP server too), the terminal and the chats, which run any program, the program that opens their files, and updating the editor: those are their accounts and their machine.
- Saving or discarding edits that are not yours, and deleting a scene or a file you did not make: that is their work. Ask first.

## Files, scenes and projects
<!-- keywords: cannot, limits, import, new file, project -->

- `asset_make` makes a small picture or sound (a plain shape, a beep) or a flat height map for `terrain_edit` (topic `scene3d`); a real one is a file of the person's, or one you order (topic `art`).
- A file of this machine comes into the assets with `asset_import` (topic `content`, recipe "Bring a file in"): a picture, sound, font, model (`model_check` only checks a `.glb`) or height map (`.r16`, or a 16-bit grayscale PNG with `height_map=true`), a file no agent made is replaced only on the person's word; `asset_delete` removes a file of `assets/` that nothing uses, only one you made or were asked to remove. Without a path to a file, ask the person for it.
- A new screen, material, node file, bindings, calculation sheet, strings or config file is `doc_open` with `create` (topic `content`, "Make a new file"), a scene `scene.new`; `doc_list(creatable=true)` says why any other kind is not made. Nobody makes a font from nothing, nor a config of a type the program lacks.
- The demo's editor app has no projects at all: none to make, open or export (`editor_commands(id="project.new")` says `available: false`). A save goes to this editor's local folder for this engine version only; an update starts again from the shipped content: warn a person who wants to keep it. An app of their own is made in the plain BagiEngine editor: its Mac app is at https://engine.bagiz.dev/editor-macos/ for approved accounts (File, Get the editor to make an app... opens it).
- The manifest is a document (`doc_open(path="project.xml")`, topic `format`): its name, start scene and description, not the stamped versions, and not under `--content-overlay`. A bindings document takes rules (topic `bindings`); point a `BindingsComponent` at it.
- Quitting and restarting the editor, and opening or making a project, are rows you run (topic `format`).

## Export
<!-- keywords: export, build the app, apk, web page, windows -->

- The downloaded Mac editor exports the open project (`export.start`) as a Mac app, web page or APK (`ExportPanel`: a box per target, `export.desktop`, `export.web`, `export.android`; `export.run` tries no APK).
- The downloaded Windows editor, the demo's editor app, a browser and a phone export nothing: `editor_commands(id="export.start")` says `available: false` and `unavailable`, and the window `ExportPanel` is `unknown_panel`. Say so at once, with the way around.
- The way around is the Mac editor (Mac app, web page, APK) or a build of the engine's sources: `python3 tools/export/export.py build --project <folder> --config release`, plus `--app --play` (the system's own app), `--platform web` or `--platform android`.
- A demo editor has no project to export: the person makes their app in the plain BagiEngine editor first.

## The running app
<!-- keywords: click, type, press, play, cannot, app input, hear, sound -->

- You can play(), step(), ui_click(), ui_back(), ui_type(), click_at(), drag_at(), scene_click(), key_down(), input_action(), ui_tree(), screenshot(), audio_state() and log_since(): you click and drag in the running app, type into its text fields, press its keys and actions, see it, read what it played and read its log.
- You cannot hear a sound, having no ears: audio_state() says which clip and bus were asked for; ask the person to judge how it sounds.

## No 3D picture in a headless editor
<!-- keywords: headless, 3d not drawn, renderer, black viewport, draws3D, hidden window -->

- A headless editor draws no 3D: `status()` says `draws3D: false`, and `play()`, `screenshot()` and `viewport_screenshot()` carry a `note` while the scene shows a mesh, a model or particles. The log line `cannot draw in 3D` there is Info, not an error, and `log_since()` does not answer it. The empty picture is no fault of the scene: do not change the camera or the materials to repair it.
- What you can still check: the values (`scene_get`), clicks (`scene_click`, `scene_pick`), scripts, 2D, UI and `log_since()`.
- For the 3D picture the person restarts the editor with a window on the GPU: the usual way, or with `--control --control-port=0 --hidden-window --backend=vulkan` in place of `--headless`, which shows nothing on their screen. Ask them: `file.restart` keeps the flags the editor was started with.

## Making and changing things
<!-- keywords: generate art, picture, new component, action, app state, c++, script input -->

- Pictures, sounds and models are generated by `artgen_generate` (topic `art`) or the Generate panel's rows (`editor_commands(group="artgen")`). Signing in to "My GPU machine" is the person's, in that panel. A preset whose row has a `price` costs money: use it only on the person's word, the price told first.
- A 3D model can be made from a picture, such as an accepted sprite: `editor_command(id="view.generate")`, pick a model preset (`art.preset.index`, its choices in `editor_panels(id="Generate")`), `editor_panel_set(id="Generate", bind="art.ref.typedPath", value="assets/artgen/<name>.png")`, `editor_command(id="artgen.reference", argument="useFile")`, `editor_command(id="artgen.run", argument="generate")`, then follow the `job`. No subject is needed then.
- No new component type, action or app state for a client: that is C++, and the editor adds none for a person either. A data-only app gets its rules from bindings and scripts, a C++ app from its own code (topic `start`, recipe "Which app is open").
- A script hears a key or a gamepad only as an action or axis of `config/InputActions.xml` (topic `scripts`, recipe "Keyboard input"), never a raw key or a swipe. You add one: doc_open(path="config/InputActions.xml"), doc_list_insert(document="config:InputActions", path="actions", value={"action": "Fire", "key": "F"}), doc_save; it applies at once.
