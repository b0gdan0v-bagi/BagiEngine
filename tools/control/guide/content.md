# Editing content

## Addresses
<!-- keywords: path, address, node path, node id, name with slash -->

- A node is a path of names from below the scene root, joined by `/`: `Board/Cell[2]`. `[n]` is the n-th child of that name counted from 0; without it the first. Inside a name write `\/`, `\[` and `\\`.
- Or the number `id` that scene_tree lists, which stays through renames and moves but not across a restart. A string is always a path, so `"7"` is a node named 7.
- A component is named by its type (`TransformComponent`), with `index` from 0 when a node holds several of it.
- A field is a property path: `x`, `color.r`. A list inside a component is a path that ends at the list: `elements`, `elements[0].children`.

## Read before you write
<!-- keywords: read first, scene_get, describe_type, before writing, field value -->

- scene_tree() lists the nodes of the active scene with their components; scene_find(name, component, field, value) lists only the nodes that match, so look for a node with it instead of reading the whole tree. scene_get(node, component) reads the fields of one component, scene_snapshot(node) a node and what is below it as JSON.
- list_types(base="IComponent", creatable=True) lists the components that can be added; describe_type(name) gives a type's fields, their kinds and enum values. With no argument list_types answers only the groups; ask with `base`.

## Write
<!-- keywords: write, edit scene, set field, add node, remove node, move node, undo -->

- Nodes: scene_add_node (`components` too), scene_rename_node, scene_move_node, scene_remove_node. scene_duplicate_node copies a node with all below it: `count` copies in a row or grid by `step`. scene_set_node sets the draw layer: higher is above.
- Components: scene_add_component adds one with default values, scene_set writes a field, scene_remove_component takes one away. Only ScriptComponent repeats on a node: `index` picks one.
- Where a node is drawn: `x`, `y` of its `TransformComponent` are the top left corner of its box, not the middle, and `width`, `height` of its `RectComponent` the size. `pivotX`, `pivotY` of that component (0 to 1 of the box, 0.5 the middle) are the point a rotation and a scale turn about: they do not move the box.
- scene_set takes a colour whole (`path="color"`, `value="#C82828"` or "r,g,b,a") or one leaf (`color.r`, 200), a UI length or corner radius too (`elements[0].width`, "90%" or 240). In scene_put a component's colour is `{"r": 200, "g": 40, "b": 40, "a": 255}`; every colour inside a canvas, `textColor` too, is the string "r,g,b,a".
- A Blender level: scene_import_layout(file) takes its layout .glb in assets/.
- List elements: scene_list_insert (with `type` for a list that holds several classes) and scene_list_remove.
- A whole subtree at once: read scene_snapshot(node), change the JSON, give it to scene_put(node, snapshot). Keep the JSON type every member has in a snapshot (a length is a string, a font size a number) and each node's `id`: a child entry without one is a new node, and what a given `children` or `components` list leaves out is removed, a node with all below it (the answer names them). A member left out of a node entry stays as it is; a component or UI element entry is taken as a whole object, so a field left out of it gets its default.
- History: undo(), redo(), history().

## Turn a node
<!-- keywords: turn a node, rotate, rotation, angle, degrees, 2d -->

`rotation` of the `TransformComponent` turns a node about its pivot: `scene_set` it to 45 (degrees, clockwise on a 2D screen); a script writes `place.rotation = 45`.

## UI screens and elements
<!-- keywords: ui, screen, canvas, UICanvasComponent, element, text, image, button -->

A screen is a `UICanvasComponent` on a node, and its `elements` are a tree. Its `space` is `Screen` (over the window: a HUD at its edges; sizes are units of `referenceWidth` x `referenceHeight`, scaled to the window) or `SceneView` (inside the scene's view, in scene units: what lines up with the level).

An element (`UIElement`, or a subclass: list_types(base="UIElement")) is a box with a name. What it shows or does comes from its `components` (list_types(base="UIComponent")): `UITextComponent` draws `text`, `UIImageComponent` a `sprite`, `UIInputClicker` makes it a button that emits `action` with `value`; toggles, sliders and text fields have components of their own.

A screen that lives in a `.ui.xml` file is a document: doc_list_insert on `elements[0].children` adds an element to it and doc_save writes the file (topic `content`, "Other documents").

## UI layout
<!-- keywords: ui layout, anchor, x y width height, fontSize, color, stack -->

Layout members of an element:

- `anchor`: `TopLeft`, `Top`, `TopRight`, `Left`, `Center`, `Right`, `BottomLeft`, `Bottom`, `BottomRight` or `Stretch`
- `x`, `y`: offsets from the anchor; `width`, `height`: sizes. All four are strings, "240" or "90%"
- `fontSize`: a number; `cornerRadius`: a string; `color`: the fill of the box as "r,g,b,a" (transparent by default)
- `layout` set to `Stack` lays the `children` out in a row or a column (`direction`)

## A UI button
<!-- keywords: ui button, UIInputClicker, add a button, scene_put elements, button json -->

A button is an entry of a canvas's `elements`. Add it with `scene_list_insert(node="<canvas>", component="UICanvasComponent", path="elements", value=...)`, `<canvas>` being the node of the canvas and `value` this:

```json
{"type": "UIElement", "name": "Play", "anchor": "Center", "y": "60", "width": "240", "height": "72", "fontSize": 32,
 "color": "214,110,52,255", "cornerRadius": "12",
 "components": [
   {"type": "UITextComponent", "text": "Play", "align": "Center", "verticalAlign": "Center"},
   {"type": "UIInputClicker", "action": "Play"}
 ]}
```

## Touch controls
<!-- keywords: on-screen stick, joystick, virtual button, mobile, phone, look area, swipe to look, camera -->

`UITouchStickComponent` is an on-screen stick, `UITouchButtonComponent` a button that holds an action, `UITouchLookComponent` an area a finger drags to turn the view. They feed `config/InputActions.xml` names (the engine's has `MoveX`, `MoveY`, `Jump`, `LookX`, `LookY`), so a script reads `input:axis` and `input:down` as usual, several fingers at once.

Give them a canvas of their own, shown on a touch device only: `scene_add_node(name="TouchControls", layer=100, components=[{"type": "UICanvasComponent", "showOn": "Touch", "useSafeArea": true}])`. Add each of these with `scene_list_insert(node="TouchControls", component="UICanvasComponent", path="elements", value=...)`, the look area first (`at` 0 in an existing canvas): it covers what is below, so a HUD canvas needs a higher `layer`.

```json
{"type": "UIElement", "name": "Look", "anchor": "TopRight", "width": "50%", "height": "100%",
 "components": [{"type": "UITouchLookComponent", "sensitivity": 1}]}
```

```json
{"type": "UIElement", "name": "Stick", "anchor": "BottomLeft", "x": "40", "y": "-40", "width": "220", "height": "220",
 "components": [{"type": "UITouchStickComponent", "axisX": "MoveX", "axisY": "MoveY"}]}
```

```json
{"type": "UIElement", "name": "Jump", "anchor": "BottomRight", "x": "-60", "y": "-60", "width": "140", "height": "140",
 "color": "255,255,255,64", "cornerRadius": "70", "components": [{"type": "UITouchButtonComponent", "action": "Jump"}]}
```

A desktop hides it. To try it there, `scene_set(node="TouchControls", component="UICanvasComponent", path="showOn", value="Always")`, `play` with `paused`, `step`, `ui_click` with `name` `Jump`, `drag_at` across the `outputRect` of `Look` (`ui_tree`), `step`, `stop`, then `scene_set(node="TouchControls", component="UICanvasComponent", path="showOn", value="Touch")` and `scene_save()`. `ui_click` releases at once: `ActionEvent` of `Jump` reaches the game, `input:down` sees no hold. `input_action` drives the stick's axes.

## Hide or disable an element
<!-- keywords: hide, hidden, show element, disable, disabled, grey out, visible -->

- Hidden: `"visible": false` in the element's entry (scene_set `elements[0].visible`). It and what is below it are not drawn, take no room and no click. A whole screen: `visible` of the canvas.
- Disabled, a button that stays on screen and does nothing: `"disabled": true` in its `UIInputClicker` (`elements[0].components[1].disabled`, the number of the clicker among its components). The box is drawn greyed, the click emits no action.
- From a script, with the full path: `bagi.set(canvas, "elements[0].style.visible", false)`, `bagi.set(canvas, "elements[0].components[1].disabled", true)`, `canvas.visible = false`.

## A choice of one among several
<!-- keywords: choice, choose one, UISegmented, radio buttons, selector, segmented, difficulty -->

A `UISegmented` is a row of buttons of which one is shown as chosen: the child whose clicker's `value` equals the UI variable named by `bind`. An entry of `elements` for scene_put:

```json
{"type": "UISegmented", "name": "Level", "bind": "level", "direction": "Horizontal", "anchor": "Center", "width": "320", "height": "56",
 "children": [
   {"type": "UIElement", "name": "Easy", "width": "160", "color": "60,70,90,255",
    "components": [{"type": "UITextComponent", "text": "Easy", "align": "Center", "verticalAlign": "Center"},
                   {"type": "UIInputClicker", "action": "Level", "value": "easy"}]},
   {"type": "UIElement", "name": "Hard", "width": "160", "color": "60,70,90,255",
    "components": [{"type": "UITextComponent", "text": "Hard", "align": "Center", "verticalAlign": "Center"},
                   {"type": "UIInputClicker", "action": "Level", "value": "hard"}]}
 ]}
```

A click only sends the action with its `value`: a script or a rule sets the variable to it, and to the first choice at the start (none is chosen while it is unset). In a script: `bagi.vars.set("level", "easy")`, and in the handler of the action `bagi.vars.set("level", event.value)`. `disabled` of the `UISegmented` greys the whole group.

## A key on a button
<!-- keywords: key on a button, shortcut, keyboard button, press with key, InputActions, hotkey -->

A key presses a button when `config/InputActions.xml` maps it to the button's `action`: both send the same event. `doc_open(path="config/InputActions.xml")`, then `doc_list_insert(document="config:InputActions", path="actions", value={"action": "Play", "key": "Return"})` and `doc_save(document="config:InputActions")` before `play`.

The key does not go through the button: a hidden or disabled one does not stop it, and the event's `value` is empty.

## UI member paths
<!-- keywords: ui paths, scene_set element, elements[0], style, anchor path -->

With scene_set the members of an element are `elements[0].anchor`, `elements[0].width`, `elements[0].fontSize`, `elements[0].color`, `elements[0].cornerRadius` (the full `style.` and `box.` paths work too) and `elements[0].components[0].text`.

## Physics
<!-- keywords: physics, body, collider, rigid body, 2d, 3d, world -->

- One node of the scene holds `PhysicsWorld2DComponent` (2D) or `PhysicsWorld3DComponent` (3D).
- A body is `TransformComponent` (the position), `RigidBodyComponent` (`bodyType`: `Static`, `Kinematic` or `Dynamic`) and a collider. `BoxColliderComponent` takes the size of the node's `RectComponent` unless its `size` is set; list_types(base="ColliderComponent") lists the others.
- A 2D body is seen only with something that draws it, such as `QuadRendererComponent` (`color`); a ball is its `shape` set to `Ellipse`, a circle in a square box.
- Units by default: a 2D world has +Y down, `gravity` (0, 9.81) and `unitsPerMeter` 100 (scene units to a metre); a 3D world has +Y up, `gravity` (0, -9.81) and `unitsPerMeter` 1. `gravity` is in metres per second squared; sizes and velocities are in scene units.
- While the scene plays, `scene_get` of a `RigidBodyComponent` answers what its body has reached in `live`. A script pushes a body with its `AddForce`, `AddImpulse` and `AddTorque`.

## Physics hits and moving a body
<!-- keywords: hitAction, collision sound, playAction, move a body, velocity, teleport, stop a body -->

- A collider's `hitAction` names an action (`ActionEvent`) sent when its shape is hit at `hitActionMinSpeed` or faster; the world's `hitSpeedThreshold` is the floor under it. `enterAction` and `exitAction` are sent when a touch begins and ends.
- A sound on a hit: an `AudioSourceComponent` with a `clip` and `playAction` set to the same name. Every source of the scene with that `playAction` plays, and one source once a frame, however many shapes are hit in it.
- A script moves a body by writing its transform: that teleports it and **keeps its velocity**. To stop it there, zero the velocities too:

```lua
local place = self:find("Ball", "TransformComponent")
local body = self:find("Ball", "RigidBodyComponent")
place.x, place.y = 300, 100
body.linearVelocity = vector.create(0, 0, 0)
body.angularVelocity = vector.create(0, 0, 0)
```

## Other documents
<!-- keywords: doc_open, node file, screen, material, config, add an element to a screen, add a component to a node, other documents -->

doc_list() names what can be edited besides the active scene (the app's content; `scope="editor"` lists the editor's own panel configs): node files (a node that several places share), `.ui.xml` screens, configs and the sprite library. doc_open(path) opens one, then doc_get, doc_set, doc_snapshot and doc_save with its `id`; history(document=...) and undo(document=...) are its history. A new file is doc_open(path, create=...) (recipe "Make a new file"); a scene is `scene.new`. A bindings document (topic `bindings`), the particle preset files (the engine's `config/ParticlePresets.xml` and an app's AppParticlePresets file: `presets` with `name` and `effect`; doc_put takes the whole `presets` list, below it doc_set a leaf) and the window config (`config/SDLWindowConfig.xml`: `window`) are edited this way. An app with no AppParticlePresets file makes it with doc_open(create="config") at the path of that name under `config/`.

Which tool changes what: doc_set one leaf; doc_put replaces a leaf, an object, a list or an element by JSON, all or nothing; doc_list_insert and doc_list_remove add and take out a list element. Per kind: a config (its objects and lists, and the elements of a factory list such as `sinks`) and the sprite library take all of them. A screen takes them at any depth (`elements[0].children`, `elements[0].components`, an element whole; not `variants`: edit the file). A node file takes them with `node` and `component` for a field or a list of a component, and without `component` doc_list_insert / doc_list_remove add and take out the node's `components` (a class) and `children` (a name, no children inside); `at` counts the entries of the file. A material has no list: doc_put `parameters.<name>`, `textures.<name>` or the whole object, `null` takes an item out. The scene has its own scene_put and scene_list_insert.

## Strings, fonts and the manifest
<!-- keywords: strings, UIStrings, translation, fonts, TextConfig, manifest, startScene -->

Three files that are no type of the engine are documents of a declared shape: the strings (doc_open(path="config/<file>.xml") of the app's `UIStrings`, id `config:UIStrings`: `default`, `languages[0].id`, `languages[0].strings[3].text`; a counted word has plural forms in place of `text`, `languages[0].strings[3].few`: `zero one two few many other`, shown by `{#key|variable}`; doc_open the strings and content_validate(document="config:UIStrings") warns of every missing key and form), the fonts (`config/TextConfig.xml`, `config:TextConfig`: `pageSize`, `families[1].faces[0].path`, `preload[0].to`) and the manifest (`project.xml`, `config:project`: `name`, `startScene`, `description`). doc_set a leaf; doc_list_insert and doc_list_remove take a list element (`languages[0].strings`, `families[1].faces`). The check runs at doc_save (`save_failed`, the file untouched) and in content_validate. A save of strings or fonts changes the file, not the running app: it reads them at its start. An app with no strings file makes one first (recipe "Make a new file").

## Make a new file
<!-- keywords: new file, create, creatable, new material, new strings file, new node file -->

doc_list(creatable=true) lists the kinds of content file: {kinds: [{create?, path, of?, reason?}]}. A kind with `create` is made by doc_open(path, create=...) at its `path` (`<name>` is yours); one with `reason` says what makes it. The new file holds the defaults and is open as a document. No undo takes the file back.

- A material: doc_open(path="assets/materials/<name>.material.xml", create="material", of="Terrain"), where `of` is a shader of the row's `of`; without it, the engine's lit surface. doc_snapshot lists the shader's parameters and textures; doc_put `parameters.<name>` or `textures.<name>`, doc_save, then name the file in a renderer's material.
- A strings file: doc_open with create="config" at the `path` of the list's UIStrings row starts it with the language `en`; doc_list_insert(document="config:UIStrings", path="languages[0].strings", value={"key": "play", "text": "Play"}), doc_save. The app reads it at its next start.
- A node file: create="node" at `config/nodes/<name>.xml` is one empty node; `sceneEditor.newNodeFile` makes one of a node of the scene.

## Add a sprite to the library
<!-- keywords: sprite, add sprite, sprite library, library:sprites, doc_list_insert -->

doc_list_insert(document="library:sprites", path="sprites", value={"name": "badge", "texturePath": "assets/skeleton/puppet.png", "srcRect": {"x": 0, "y": 0, "w": 32, "h": 32}}) adds the entry at the end (`at` puts it elsewhere). The `name` is required and unused, else `out_of_range`; the library is open with no doc_open. doc_list_remove(document="library:sprites", path="sprites", at=2) takes one out, `undo(document="library:sprites")` brings it back, doc_save writes the library. A put of `sprites[i]` or of its `srcRect` changes an entry.

## Add a logger sink
<!-- keywords: logger, sink, add sink, LoggerConfig, factory list, type -->

doc_open(path="config/LoggerConfig.xml"), then doc_list_insert(document="config:LoggerConfig", path="sinks", type="FileSink", value={"filename": "app.log", "minLevel": "Warning"}) adds a sink; `type` is a name of the list's factory (list_types(base="ILogSink", creatable=True) lists the classes), an unknown one is `unknown_type`. A `value` leaves the fields it does not name at their defaults. doc_list_remove(path="sinks", at=i) takes one out; doc_save keeps every other element, comment and attribute of the file as written.

## Make a calculation sheet
<!-- keywords: calculation sheet, formulas with units, engineering calculation, limits, unit error, sheet_read -->

A sheet is `config/<Name>.xml`: inputs and formulas with units and limits, computed with no code; `<Name>` is yours. A formula reads the other rows by name; a number written in it has no unit, so a quantity is an input.

1. `doc_open(path="config/<Name>.xml", create="sheet")`
2. The inputs, one call a row:
   - `doc_list_insert(document="config:<Name>", path="inputs", value={"name": "force", "value": 1, "unit": "kN"})`
   - `doc_list_insert(document="config:<Name>", path="inputs", value={"name": "d", "value": 10.5, "unit": "mm"})`
   - `doc_list_insert(document="config:<Name>", path="inputs", value={"name": "lead", "value": 3, "unit": "mm"})`
   - `doc_list_insert(document="config:<Name>", path="inputs", value={"name": "mu", "value": 0.12, "min": "0.05", "max": "0.3"})`
3. A formula, here with a wrong unit: `doc_list_insert(document="config:<Name>", path="formulas", value={"name": "torque", "unit": "N", "expr": "force * d / 2 * (lead / (pi * d) + mu)", "max": "11"})`
4. `doc_save(document="config:<Name>")` is refused and the message names the row: a force times a length is no `N`.
5. `doc_set(document="config:<Name>", path="formulas[0].unit", value="N*m")`, then `doc_save(document="config:<Name>")`.
6. `sheet_read(sheet="<Name>")`: each row's value, and whether it is within its limits. A saved change is computed at once.

7. A `SheetLinkComponent` puts a value into a field of the scene, or of a script (`values.<name>`): `scene_add_node(name="Linked", components=[{"type": "TransformComponent"}, {"type": "SheetLinkComponent", "links": [{"value": "<Name>.torque", "component": "TransformComponent", "field": "x"}]}])`, then `scene_get(node="Linked", component="TransformComponent", path="x")`.

A UI text shows `{sheet.<Name>.torque}`; a script reads `bagi.sheet` (topic `scripts`, "Values of a calculation sheet").

## Check and save
<!-- keywords: validate, content_validate, save, scene_save, edit group -->

- `content_validate(cook=True)` checks the active scene, unsaved edits included: each finding names the node and says what is wrong (a button too small to touch, a text that does not fit, a body without a world). Fix the errors.
- `scene_save()` writes the active scene, `doc_save(document)` a document. Both say which file they wrote.
