# What each tool takes and answers

One section per tool: the answer, the rules of its arguments and the errors it can refuse with (`errors` says what to do about a code). Addresses and the order of work are in `content`; scripts in `scripts`. A refused call changes nothing unless the section says otherwise. `guide(topic="app")` is no page of this guide: it says what the program is, put together from the running editor, and takes no `recipe`.

## scene_tree
<!-- keywords: scene_tree, list nodes, scene nodes, paths, tree -->

Answers `{scene, nodes: [{path, id, layer, name, components: [type names]}], truncated, view?}`, depth first.

- `view` is `{width, height}`, the default view of the scene in scene units; none for a scene without one (a unit is then an output pixel). Topic `scenes`, "The size of the view and the camera".
- A path names a place, not an object: after a node was added, removed or renamed it may name another node, so list the tree again.
- An id names one node and stays through adds, removes, moves and renames; the id of a removed node is `node_not_found` and goes to no other node. Ids are not saved and belong to this run of the app, so a recording that must replay uses paths.
- Pass a listed path (a string) or id (a number) as the `node` of the scene tools; a string is always a path.
- `node`: list only that node and what is below it. `limit`: the most nodes, 1 to 5000, default 500; `truncated` says some are left out.
- Errors: `no_scene`, `node_not_found`, `invalid_params` (a bad path, id or limit).

## scene_find
<!-- keywords: scene_find, find node, search nodes, nodes by name, nodes by component, nodes with a value -->

Finds the nodes of the active scene that meet every criterion given, instead of reading the whole `scene_tree`. Answers what `scene_tree` does: `{scene, nodes: [{path, id, layer, name, components}], truncated}`; nothing found is an empty `nodes`.

- `name`: a text the node's name contains (case-sensitive). `component`: a type name the node holds, as `scene_get` takes it.
- `field` and `value` (both, and `component`): a property path of that component, as the `path` of `scene_get`, whose value equals `value`. A number equals a number of any width (`3` finds a float `3.0`), a string a string, a bool a bool; no other kind matches, and a component without that path does not match.
- `limit`: the most nodes, 1 to 5000, default 500; `truncated` says some are left out. Generated nodes are searched too.
- Errors: `no_scene`, `invalid_params` (no criterion, `field` without `value` or `component`, a `value` that is no scalar, a bad `limit`), `invalid_path` (a malformed `field`).

## scene_get
<!-- keywords: scene_get, read component, fields of a component, component value -->

Reads a component of a node of the active scene: `{node, id, component, path, value}` with `path`, else `{node, id, component, fields}` with every saved field.

- The answer has both the path and the id, and `node` is the node's path now when you gave the id.
- A `RigidBodyComponent` whose body is simulated also answers `live` without `path`: `{angularVelocity, awake, linearVelocity}`, what the body has reached. `fields.linearVelocity` stays what was written. There is none while the scene is only edited or the body is disabled.
- `component` is a type name of the node's components ("TransformComponent"); `index` picks one of several of that type, from 0; `path` is one field ("x", "color.r").
- A vector, a quaternion or a rect at `path` answers its members (`rotation`: `{x, y, z, w}`), a colour, a UI length and corner radii the text `scene_set` takes. A list or another struct is `not_a_value`.
- A UI element shows its style in `fields` as flat values (`width`), but a path goes through `style`: `elements[0].style.width.value` and `elements[0].style.width.unit`. A `not_found` message names where a member lies.
- Errors: `no_scene`, `node_not_found`, `component_not_found`, `invalid_params`, and for `path` `invalid_path`, `not_found`, `not_a_value`.

## scene_set
<!-- keywords: scene_set, set field, write value, change a field, component field -->

Writes one field of a component of a node, as an edit in the editor's inspector does, and answers `{node, id, component, path, value}`: what the field holds now.

- `node`, `component`, `index` and `path` as in `scene_get`. The editor shows the user the node you changed, and the scene is unsaved until it is saved there.
- No node, component or list element is added or removed, and a node's name and layer cannot be written (`scene_rename_node`, `scene_set_node`).
- A colour, a UI length or the corner radii are written whole, as one step: `path="color"` with "#RRGGBB", "#RRGGBBAA" or "r,g,b,a"; a length with "90%", "240" or a number; radii with a number or "8,8,0,0". `value` in the answer is that text. A leaf works too (`color.r`, 200). A theme token "@name" needs scene_put.
- A vector of three (`size`, a script's `values.<field>` of type vector) is written whole the same way: "x,y,z", one step; `value` answers that text.
- A `rotation` (any quaternion field) is written in degrees the same way: a number turns about Z (clockwise on a 2D screen), "x,y,z" are the angles the inspector shows; `value` answers "x,y,z". `scene_get` and `scene_snapshot` show the quaternion, and a leaf of it works too (`rotation.w`).
- On a canvas element `x`, `width`, `anchor`, `fontSize`, `cornerRadius` and the like need no `style.` or `box.` (`elements[0].width`); the answer's `path` is the full one.
- A name field (a sprite id, an action, a texture path) takes a new text only while the program runs the editor (`status.runMode` "Editor"); in the Play mode only a text the app already knows, or "". A refused text is the error `interning`.
- Errors: `no_scene`, `node_not_found`, `component_not_found`, `invalid_params`, `invalid_path`, `not_found`, `not_a_value`, `type_mismatch`, `out_of_range`, `read_only`, `hidden`, `interning`. A refused write changes nothing.

## scene_set_node
<!-- keywords: scene_set_node, node layer, draw layer, order -->

Sets the draw layer of a node (an int32) through `SceneNode::SetLayer`, as one step of the scene edit history. Answers `{id, layer, node}`.

- A node's name is `scene_rename_node`'s.
- Errors: `no_scene`, `node_not_found`, `invalid_params`.

## scene_add_node
<!-- keywords: scene_add_node, add node, new node, create node, child -->

Adds a node named `name` below `parent` at `index`, with `layer` and `components` when given. Answers `{id, node}`.

- `parent` is a path or id (none: the scene root); `index` counts among all its children (none: the last).
- `components` are entries as `scene_snapshot` writes them (`[{"type": "TransformComponent", "x": 10}]`, a field left out has its default), read as `scene_put` reads a new node: all of it or nothing.
- The `values` of a script are a list, every value a text: `{"type": "ScriptComponent", "script": "assets/scripts/patrol.luau", "values": [{"name": "speed", "value": "80"}]}`.
- One step of the scene edit history; `undo` takes it back with the same ids. A name the pool lacks goes in only while the program runs the editor.
- Errors: `no_scene`, `node_not_found`, `generated_node`, `interning`, `invalid_params`, `bad_snapshot`, `unknown_type`, `component_exists`, `read_only`, `hidden`.

## scene_remove_node
<!-- keywords: scene_remove_node, remove node, delete node -->

Removes a node and what is below it. Answers `{id, node}`: the node as the request named it.

- One step of the scene edit history.
- Errors: `no_scene`, `node_not_found`, `generated_node`, `invalid_params`.

## scene_move_node
<!-- keywords: scene_move_node, move node, reparent, under another, new parent -->

Moves a node below `parent` at `index`. Answers `{id, node}`: the node's path now.

- `index` is counted after the node left its old place (none: the last).
- `parent` is required: pass null for the scene root. The member is never left out, so a forgotten parent is not a move to the top level. Into the node itself or below it is `invalid_params`.
- Errors: `no_scene`, `node_not_found`, `generated_node`, `invalid_params`.

## scene_rename_node
<!-- keywords: scene_rename_node, rename node, node name -->

Renames a node and answers `{id, node}`: the path after the change.

- `name` is not empty, not all spaces, with no control character; namesakes are allowed.
- Paths that went through the old name may name another node now: list the tree again.
- Errors: `no_scene`, `node_not_found`, `generated_node`, `interning`, `invalid_params`.

## scene_duplicate_node
<!-- keywords: scene_duplicate_node, duplicate node, copy node, clone node -->

Copies a node with its components and everything below it, right after it. Answers `{id, node}` of the **copy**.

- The copy is called `Name (copy)`, `Name (copy 2)` and so on, and `node` is its path; `name` gives every copy that name instead (the rules of `scene_rename_node`).
- `count`: that many copies (1 to 256), in order after the node; the answer then has `copies: [{id, node}]`, and `id`, `node` are the first.
- `step` `{x, y, z?}` is added to the `TransformComponent` place for each next copy, the node itself being the first of the row. `columns` with `step` and `rowStep` fill a grid row by row: `{count: 11, step: {x: 40, y: 0}, columns: 4, rowStep: {x: 0, y: 40}}` makes 4 by 3 from one tile.
- One step of the scene edit history: `undo` removes the copies, `redo` brings them back with the same ids. It replaces `scene_add_node`, `scene_add_component` and a `scene_set` per field.
- The scene root cannot be copied.
- Errors: `no_scene`, `node_not_found` (also the root), `generated_node`, `interning`, `invalid_params` (also `step` for a node with no `TransformComponent`).

## scene_add_component
<!-- keywords: scene_add_component, add component, attach component, new component -->

Adds a component of a factory type (`list_types` with `creatable`) with its default fields; `scene_set` then writes them. Answers `{component, id, index, node}`.

- `component` is the type name, as in `scene_remove_component` and `scene_set` (the control method's own param is `type`).
- A node that holds the type already is `component_exists`, unless the type allows several (`ScriptComponent`): the new one comes after those, `index` being its place among them.
- Errors: `no_scene`, `node_not_found`, `generated_node`, `unknown_type`, `component_exists`, `invalid_params`.

## scene_remove_component
<!-- keywords: scene_remove_component, remove component, delete component -->

Removes a component from a node: the one `index` names among those of its type (from 0; none: the first). Answers `{component, id, node}`.

- Only a type that allows several (`ScriptComponent`) takes another `index` than 0 (`invalid_params`).
- Errors: `no_scene`, `node_not_found`, `component_not_found`, `generated_node`, `invalid_params`.

## scene_move_component
<!-- keywords: scene_move_component, reorder scripts, script order, move component -->

Moves a component to the place `to` (from 0) among those of its type on a node, as one step of the history. Answers `{component, id, index, node}`.

- The scripts of a node `start` and update in this order. `index` names the one that moves (from 0; none: the first).
- Only a type that allows several (`ScriptComponent`) has a place but 0 (`invalid_params`, also past the last); the place it holds already is no step.
- Errors: `no_scene`, `node_not_found`, `component_not_found`, `generated_node`, `invalid_params`.

## scene_list_insert
<!-- keywords: scene_list_insert, list insert, add element, add to list, ui element -->

Inserts an element into a list of a component and answers `{at, component, id, node, path, size}`.

- `path` ends at the list (`elements`, `elements[0].children`, `variants`). `at` is the position from 0 (none: the end).
- `type` is a class of the list's factory, for a list of objects of several classes (a canvas: a UI element, or a UI component for `components`); none for every other list.
- `value` (a canvas's element and component lists) is the whole element as `scene_snapshot` shows it, its `children` and `components` included, one step: its `type` may stand for `type`. A field left out gets its default. Without `value` the element has default values, which `scene_set` fills; several fields of an element that is there are `scene_put`'s.
- A member that is none of the tool's arguments is `invalid_params`.
- Errors: `no_scene`, `node_not_found`, `component_not_found`, `generated_node`, `not_a_list`, `invalid_path`, `not_found`, `out_of_range`, `unknown_type`, `type_mismatch`, `component_exists`, `bad_snapshot`, `interning`, `invalid_params`.

## scene_list_remove
<!-- keywords: scene_list_remove, list remove, remove element, remove from list -->

Removes the element at position `at` (required) of a list of a component. Answers `{at, component, id, node, path, size}`.

- `node`, `component`, `index` and `path` as in `scene_list_insert`. An `undo` brings the element back.
- Errors: `no_scene`, `node_not_found`, `component_not_found`, `generated_node`, `not_a_list`, `invalid_path`, `out_of_range`, `invalid_params`.

## scene_snapshot
<!-- keywords: scene_snapshot, snapshot, node json, copy subtree, read subtree -->

A node and what is below it as exact JSON, what a save would keep, with runtime ids. Answers `{id, node, scene, snapshot, truncated}`.

- `node` none is the scene root. `depth` counts node levels below the node (0: that node alone; none: all).
- What it answers `scene_put` takes back.
- Errors: `no_scene`, `node_not_found`, `snapshot_too_large` (pass `depth` or a deeper node), `invalid_params`.

## scene_put
<!-- keywords: scene_put, put snapshot, write subtree, many changes, paste subtree -->

Makes a node and what is below it match a snapshot entry (read with `scene_snapshot`, edit, put back), all or nothing, as one history step.

- A member that a node entry leaves out stays as it is; a component or UI element entry is a whole object, so a field left out of it gets its default. `content` shows the shape.
- A `rotation` of a component also takes degrees, a number about Z or "x,y,z".
- `node` is required: pass null for the scene root.
- Keep the `id` of every node of the snapshot: a child entry without one is a new node. A live child that no entry of a given `children` list names is removed with what is below it, a component that no entry of a given `components` list matches is removed.
- Answers `{added, changed, id, node, removed: [{id, path, components}], removedComponents: [{id, path, type}], scene}`, with the paths as before the put; `changed` false is no step.
- Errors: `no_scene`, `node_not_found`, `generated_node`, `interning`, `read_only`, `hidden`, `unknown_type`, `component_exists`, `bad_snapshot`, `invalid_params`.
- A `bad_snapshot` names the bad fields together (the first few, then a count), each with what it wants: fix all of them before the next put.

## scene_import_layout
<!-- keywords: scene_import_layout, import layout, blender level, level layout, import again -->

Makes the nodes of a layout `.glb` (a level laid out in Blender whose pieces are models of their own) in the active scene, or updates them by name when imported again. Answers `{added, changed, id, kept, node, skipped: [{name, reason}], updated}`.

- `file` is a virtual path under `assets/` ending `.glb`, never a path of this machine. `parent` is a path or id (none: the scene root); `name` is the node below it that holds the layout (none: the file's name).
- A piece takes the model under `assets/models/` that the file names; its camera and lights become nodes too. Read `skipped`: a model that is not found is one, and its node is made all the same.
- Importing again moves and re-writes the nodes of the same names, over the editor's changes of a transform, model, camera or light too. Nothing is removed: `kept` lists the nodes below the root that no node of the file is.
- One step of the scene edit history; an unchanged file records none (`changed` false). Call `content_validate` after it.
- Errors: `no_scene`, `node_not_found`, `generated_node`, `interning`, `bad_layout`, `invalid_params`.

## undo
<!-- keywords: undo, undo, take back, revert, last change -->

Takes back `steps` (default 1) steps of the scene's edit history, or of the document with that id (`doc_list`). Nothing to apply is applied: 0, no error.

- `dropped: true` says a step whose commands no longer fit the scene (a node it names is gone) was skipped and the rest was taken back.
- Refused with `edit_open` while an edit group is open (end it first).
- Errors: `no_scene`, `edit_open`, `invalid_params`, and for a document `not_editor`, `unknown_document`, `unsupported_kind`, `not_editable`.

## redo
<!-- keywords: redo, redo, redo change, apply again -->

The reverse of `undo`, with the same params, answer and errors.

## history
<!-- keywords: history, history, steps, undo list, what changed -->

The newest `limit` (default 50) steps of the scene's edit history, oldest first, with the open edit group (`{group}`), or of a document's history. Reads and changes nothing.

- A step of field edits of the scene adds `node` (its path; left out when the node is gone), `component` and `edits`: `[{path, before, after, truncated?}]` with the values as the file holds them, at most 8 (`editsOmitted` counts the rest), each value cut at 64 bytes. Another step has its `label` only.
- Errors: `no_scene`, `invalid_params`, and for a document `not_editor`, `unknown_document`, `unsupported_kind`, `not_editable`.

## scene_save
<!-- keywords: scene_save, save scene, write to disk, save -->

Writes the active scene to its SceneConfig file (the overlay's when the app runs with `content_overlay`). Answers `{file, notes, persistent, problems, scene}`.

- `notesStale` (true): the project has no notes, or content is newer than they are. When this work made a section false or taught something that lasts, `project_note_write` it.
- `problems` is `{errors, warnings}`, the counts of `content_validate` for the saved scene; errors do not stop the save, so read it (`content_validate` lists them).
- Writes no node file and no screen (`doc_save` does). Refused with `edit_open` while an edit group is open.
- Errors: `no_scene`, `edit_open`, `save_failed`.
- `save_failed` writes nothing and says why. `SceneConfig` or the scene changed outside: an editor without unsaved edits of the scene reads it again by itself; with them, ask the person, then `editor_command` `sceneEditor.reloadFromDisk` (drops the edits) or `sceneEditor.saveOverDisk` (writes over the file). The file was deleted or moved: it refuses once, and the next save writes it anew. A scene whose origin was shifted is not written, nor is one during a Play.

## sheet_read
<!-- keywords: sheet_read, calculation sheet, computed value, limit, margin, factor of safety -->

Reads the calculation sheets of the app: config files with the root `<Sheet>`, named by the file (`config/<Name>.xml` is the sheet `<Name>`).

- No `sheet`: `{sheets: [{brokenLimits, errors, name, ok, rows}]}`. `ok` false: the sheet has errors and no values.
- `sheet`: `{name, ok, rows: [{name, value, unit?, title?, expr?, min?, max?}]}`, the inputs and then the formulas; `value` is in `unit`.
- A limit is `{bound, margin, ok, factor?}`: `margin` is positive on the allowed side, in the row's unit; `factor` is how many times over the value is inside, for a positive value and bound. A broken limit is an answer, not an error.
- With errors: `{name, ok: false, errors}`, each naming its row and column (`formula 'torque', column 14: ...`).
- Errors: `unknown_sheet`, `invalid_params`.

## sheet_export
<!-- keywords: sheet_export, report, LaTeX, Markdown, export a calculation sheet, report template -->

Writes what a calculation sheet computed as a file a person reads. Answers `{text, path?}`.

- `sheet`: the whole sheet as a LaTeX document: inputs, each formula with its numbers put in, the value, the limits.
- `template`: a Markdown (extension `md`) or LaTeX (`tex`) file under `assets/reports/`, filled with sheet values; `text`, when given, is saved as that file first. The topic `content`, "Write a report from a calculation sheet", has the placeholders.
- `out`: the file under `assets/reports/` that takes the answer; it keeps the extension of the template (`tex` for `sheet`). Only an earlier export, which ends with a comment saying so and holds no placeholder, is replaced: any other file there is `invalid_params`. Without it only a given template is written.
- A filled report is not refilled when a sheet changes: call again.
- Errors: `unknown_sheet`, `report_failed`, `write_failed`, `invalid_params`.

## content_validate
<!-- keywords: content_validate, validate, check content, findings, before saving -->

Checks content as a whole and writes nothing: the active scene, or the open document with that id (`doc_list`), unsaved edits included.

- Answers `{checked, document, errors, findings: [{component, document, field, id, kind, message, node, severity}], ok, truncated, warnings}`; `ok` is errors == 0.
- `cook` adds what the cook finds (use it before a save).
- A `Layout` finding does not depend on the window: a Screen canvas is measured at its reference size and a SceneView or World one at the scene's default view, at density 1, and the message names that target. `ui_tree` shows the live window, so its layout issues can differ.
- `project` (not with `document`) checks every loaded scene and, in the editor, every node file, screen and material in one call: `document` is `project`, `checked` counts what was looked at, and the `document` of a finding is the scene (`scene:<name>`) or document it stands in (empty in a single check). A document it had to open is closed again, so `doc_list` says the same after; a document you opened and edited is checked with its edits. The sprite library and the configs are not checked. It runs on the main thread: a large project takes a moment. Use it before the last `scene_save`.
- Findings: errors come first, the list is cut at a limit (`truncated`), `errors` and `warnings` count all. A field that names a file by an absolute path of this machine is an error: bring the file in with `asset_import`.
- Errors: `no_scene`, `invalid_params`, and for a document `not_editor`, `unknown_document`, `not_editable`, `unsupported_kind`.

## doc_list
<!-- keywords: doc_list, documents, list documents, node file, config, screens -->

Lists the content documents the editor can edit: `{documents: [{dirty, file, id, kind, name, open, path, scope}]}` sorted by id.

- `kind` keeps one kind (scene, nodeFile, config, library, uiDocument, material, appDocument). `scope` keeps `app` (the app's content, the default of this tool), `editor` (the editor's own panel configs, `config/panels/`) or `all`. Editor run mode only.
- `creatable: true` answers instead `{kinds: [{create?, path, of?, reason?}]}` sorted by `path`, whatever `kind` and `scope` say: every kind of content file. A kind with `create` is made by `doc_open` at `path` (a pattern where a name is yours), `of` the choices of its `of`; one with `reason` is not made that way, and the reason says what does.
- Errors: `not_editor`, `invalid_params`.

## doc_open
<!-- keywords: doc_open, open document, open file, node file, ui.xml, new file, new screen, new material -->

Opens a content file by its virtual path (the `path` of a `doc_list` row, `config/nodes/<name>.xml`) and answers its row; `id` is the `document` of the other doc tools. Opening an open document keeps its edits.

- `create` makes a file that does not exist, in the content overlay when there is one, and opens it. The word and the path are a row of `doc_list(creatable=true)`: `screen` (`assets/[<folder>/]<name>.ui.xml` with no elements), `material` (`assets/[<folder>/]<name>.material.xml`; `of` is its shader, without it the engine's lit surface), `node` (`config/nodes/[<folder>/]<name>.xml`, one empty node), `bindings` (`config/<Name>.xml`: a `context` with the level `ui`, no rules), `sheet` (`config/<Name>.xml`: a calculation sheet with no rows) or `config` (a config the program has a type for, such as `AppParticlePresets`, the strings file or a content root's document, at its defaults). Names are `A-Z a-z 0-9 _ -`. A path or a config name that is taken, a name with no type, an unknown `of` and an `of` for a kind that takes none are refused with nothing written. There is no undo of the file.
- Without `create` a file that does not exist is not made.
- Errors: `not_editor`, `unknown_document`, `not_editable`, `unsupported_kind`, `invalid_params`, `save_failed`.

## doc_get
<!-- keywords: doc_get, read document, document value, config value -->

Reads one value of a document: `{document, path, value}`.

- A document that `doc_list` shows with `open: false` is opened by the read; a scene that is not shown is not. A write takes `doc_open` first.
- The address is `path` (field names joined by dots, [i] for a list element). The scene and a node file also take `node`, `component` and `index` as `scene_get` does (the scene needs `node`; a node file's is a path below its node, never an id, and none is that node); a config, the sprite library (`sprites[0].name`) and a screen take `path` alone.
- Errors: `not_editor`, `unknown_document`, `not_editable`, `invalid_params`, `not_found`, `not_a_value`, `node_not_found`, `component_not_found`, `invalid_path`.

## doc_set
<!-- keywords: doc_set, set document value, edit config, edit document -->

Writes one value of a document as one step of its history (`undo` with the document id takes it back) and answers `{dirty, document, path, value}`: what it holds now.

- The address as in `doc_get`. The edit stays in memory until `doc_save`.
- `config:ApplicationConfig` answers `warning` too (here and in `doc_save`): it is read when the program starts, so only the next start changes.
- Errors: those of `doc_get` and of `scene_set` (`type_mismatch`, `out_of_range`, `read_only`, `hidden`, `interning`), and `edit_open` for a scene document while another client's edit group is open.

## doc_put
<!-- keywords: doc_put, put document value, replace subtree, replace list, edit config object, edit screen element, edit material parameter -->

Replaces what `path` names (a leaf, an object, a whole list, an element) by JSON as one step of the document's history, all or nothing, and answers `{changed, dirty, document, path}`; `changed` false is no step. It does not answer the new value: `doc_get` or `doc_snapshot` reads it.

- The address as in `doc_get`. `value` is read as `scene_put` reads a snapshot: every member has the JSON type the field has (`doc_snapshot` shows them), a refused call changes nothing.
- Configs, the sprite library, screens (`elements[0].children[1].style`, an element whole; not `variants`) and materials (`parameters.<name>`, `textures.<name>`, the whole object, `null` takes one out) take `path` alone. A node file takes `node`, `component` and one whole top-level field of the component (a path below it is `type_mismatch`: `doc_set` the leaf). Without `component` only `layer` is put. The scene has `scene_put`.
- Errors: those of `doc_set`, and `invalid_params` (a value the field does not read), `not_editable`.

## doc_list_insert
<!-- keywords: doc_list_insert, add to document list, add sprite, add sink, list element, add screen element, add component to node file -->

Adds an element to a list of a document as one step and answers `{at, dirty, document, path, size}`; an `undo` with the document id takes it back.

- `path` ends at the list (`sprites`, `sinks`, a list inside a config object, a screen's `elements[0].children`). A node file with `component` edits a list of the component; without one `path` is `components` (`type` or `value.type`) or `children` (`value` `{name, layer?, type?, components?}`, no `children` inside) of `node`. A material has no list: `not_editable` says to `doc_put` its items. `at` is the position from 0 (none: the end). `type` is a class of the list's factory (a logger sink; `value` may carry its own `type` instead, or the same one), none for every other list.
- `value` is the new element as a file holds it (`{name, texturePath, srcRect}` for a sprite); none gives a default element, which a sprite cannot be, since its name is required.
- Errors: those of `doc_put`, and `not_a_list`, `out_of_range`, `unknown_type`.

## doc_list_remove
<!-- keywords: doc_list_remove, remove from document list, remove sprite, remove sink, remove screen element -->

Removes the element at position `at` (required) of a list of a document as one step and answers `{at, dirty, document, path, size}`; an `undo` with the document id brings it back.

- `path` as in `doc_list_insert`.
- Errors: those of `doc_list_insert` but `unknown_type`.

## doc_snapshot
<!-- keywords: doc_snapshot, document snapshot, document json, whole document -->

A document as JSON: `{document, value}`: the whole document, or what the address names (`path`, `node`, `component`, `index` as in `doc_get`).

- It opens a listed document that is not open, as `doc_get` does.
- Errors: those of `doc_get`.

## doc_save
<!-- keywords: doc_save, save document, write document -->

Writes the edits of a document to its file (the overlay's under `content_overlay`) and answers `{document, file, notes, persistent}`; with nothing unsaved it writes nothing.

- `notesStale` (true): as for `scene_save`.
- A scene, node file or screen is refused with `edit_open` while an edit group is open: commit or roll back first.
- Errors: `not_editor`, `unknown_document`, `not_editable`, `save_failed`, `edit_open`.
- `save_failed` says why. A scene: as for `scene_save`. A config changed outside and not yet read again: once it is read the unsaved edits are dropped, so write them again, then save. A config deleted or moved: it refuses once, and the next `doc_save` writes it anew. A config that `tools/tables` generated is never written: change the sheets the message names and import them.

## list_types
<!-- keywords: list_types, types, type names, search types, find a component, base class, creatable -->

Lists the reflected types in tiers: the type names a `scene_add_component` `component`, a `scene_list_insert` `type` or a snapshot `type` takes.

- No `base` and no `query`: `{groups: [{base, count}], hint, total}`, the factory bases (`IComponent`, ...) and how many types each holds. Read on with `base`.
- With `base` or `query`: `{total, truncated?, types: [{name}], hint?}`, sorted by name (with `query`: name matches first, then field, then help, each by name). `truncated` says `total` is above the rows: narrow with `query` or a more derived `base`, or raise `limit`.
- `base`: only the types derived from that one (`recursive`, default true, false for the direct ones). `creatable`: only those a factory can make.
- `query`: a word (at most 64 bytes) in a type name, in the name of one of its fields or in a field's help; a row then also says `match` (`name`, `field` or `help`) and `field`. `limit`: 1 to 200, default 50.
- `fields`: extra row members, any of `parent`, `purpose`, `icon`, `abstract`, `creatable`, `fields`, `methods` (the last two are counts).
- Errors: `unknown_type`, `invalid_params` (an unknown argument too: the message lists the ones taken).

## describe_type
<!-- keywords: describe_type, describe type, fields of a type, type name, field help -->

Describes one reflected type: `{name, parent?, bases, purpose, icon, abstract, creatable, factoryBase?, derivedCount, allFields}`.

- An `allFields` entry is `{name, type, owner, attributes}`: range, read only, hidden; the fields of the type itself are those whose `owner` is its name. A math value is a `type` of kind `opaque` with its name in `object` and the parts a path reaches in `members` (`size.x`).
- `fields`: extras to add, any of `methods`, `allEvents`, `derived` (the direct derived types), `help` (the help text of the fields that have one) and `example`.
- `example` is a new object of the class with its default values, as `scene_put` and `scene_add_node` take it: a component entry, or for a UI element or UI component class an entry of `elements` or of an element's `components`. A type that is not made from data has none.
- Errors: `unknown_type`, `invalid_params` (an unknown argument too).

## editor_state
<!-- keywords: editor_state, editor state, unsaved, dirty, documents -->

The unsaved changes of the editor panels, and the kind of app: `{anyDirty, documents, appType?}`, the documents sorted by `id`.

- A document is `{id, kind, name, dirty, path, file}`: `kind` is scene, nodeFile, config, library, uiDocument, material or appDocument; `dirty` is what the panel's Save button (or `doc_save`, for a document no panel holds) would write; `path` is the virtual path (`config/SceneConfig.xml`) and `file` the real file a save writes (the copy in the `content_overlay`, when one was given).
- `appType` is the type of the active app: `ProjectGame` is a data-only app, any other a C++ app (topic `start`, recipe "Which app is open"). Left out when no app is active, which is the editing mode: it is there while the app plays.
- An app in the Play run mode is an error.

## state_dump
<!-- keywords: state_dump, save moment, running state, state file -->

Writes the moment of the playing app to a file: `{app, path, unsaved: [{what, why}]}`. It saves no scene and changes nothing.

- The file holds the scenes with the nodes made while playing, the clock, the UI variables and the windows, and the run state of components: physics velocities, animation times, what a script's `save` gives, `math.random`, and what the app saves itself. `unsaved` names what it does not hold, such as particles, physics solver state and a script without `save` and `restore`: none of it comes back.
- `path` is a file on the editor's machine ending in `.state.xml`; an existing file is replaced.
- Errors: `not_playing`, `no_active_app`, `invalid_params`, `dump_failed`.
- The editor commands `play.saveState` and `play.loadState` (the App menu, `editor_command`) call the two methods, by default on a file of the editor's own folder.

## state_load
<!-- keywords: state_load, load moment, return to moment, state file -->

Loads a file of `state_dump` over the playing app, which goes on from that moment: `{app, unsaved}`, with a row `nodes` when a node of the file could not be made and a row `the app's own state` when the app did not take its data. stop() still brings the scenes back as they were at play.

- The nodes are made anew with new ids: list them again with scene_tree.
- Only the build and the app that wrote a dump read it. A refused file leaves the app as it was.
- Errors: `not_playing`, `no_active_app`, `invalid_params`, `dump_version`, `dump_invalid`, `dump_failed`.

## script_list
<!-- keywords: script_list, scripts, list scripts, luau files -->

The Luau script files under assets/: `{scripts: [virtual path]}`, sorted.

## script_read
<!-- keywords: script_read, read script, script source -->

The text of a script file: `{path, text}`.

- `path` is its virtual path, `assets/...luau`, as `script_list` gives it; nothing else is read.
- Errors: `invalid_params` (not such a path), `unknown_script` (no such file).

## script_write
<!-- keywords: script_write, write script, create script, save script, errors -->

Writes a Luau script file, new or over the old one, and answers `{path, file, created, swapped, error?}`. Read guide("scripts") and `script_guide` first.

- `path` is `assets/...luau` (folders are made). `text` is the whole file, at most 64 KiB; `script_read` first when the file exists.
- With `old`, only that piece of an existing file changes: `text` replaces it and the rest stays. `old` is copied from the file as it is, indents and line ends included, and has to be in it exactly once: take more lines around it when it is not.
- The file is on disk at once: it is no edit of the scene, so `undo` does not take it back; `project_restore` does, in an open project.
- `created`: there was no such file. `swapped`: a running or loaded script took the new code. `error`: why the text does not compile or cannot replace the running code ("path:line: message"); the file is written all the same, so fix it and write again.
- A script runs only when a ScriptComponent's field `script` names it (`scene_add_component`, `scene_set`) and the scene plays.
- Errors: `invalid_params` (the path, the size, no file for `old`, or `old` not found exactly once; nothing is written), `write_failed`.

## script_reload
<!-- keywords: script_reload, reload script, run script again -->

Reads the changed script files again and replaces the running code: `{scripts: [{path, swapped, error?}]}`.

- Listed: the scripts a ScriptComponent has started or failed to start, and a file that a ScriptComponent names but that has not run yet (the scene is not played): its row has `swapped: false` and, when the file does not read or compile, the `error`. `script_write` has reloaded what it wrote.
- `path`: that one script only. `swapped`: the call replaced the code.
- Errors: `invalid_params`, `unknown_script` (no ScriptComponent of a loaded scene names that path).

## script_log
<!-- keywords: script_log, script log, script errors, print -->

What scripts printed and their errors (with file and line): `{lines: [{sequence, level, message}], next, dropped, truncated?}`.

- The lines of `print`, which the program's log of warnings and errors leaves out, are here.
- `mark` is the `next` of an earlier answer, for the lines since then; without it the newest 200 at most, with `truncated: true` when older ones were left out (`mark: 0` is every kept line). `dropped`: how many lines since the mark are no longer kept.
- Errors: `invalid_params`.

## script_guide
<!-- keywords: script_guide, script guide, luau reference, script api -->

The Luau script API of this app. How a script runs, with a worked example, is guide("scripts"): read both before you write a script.

- With no `type`: a line that names that topic, then the index: the roots, global events and components this app has, with their fields, and for an app with UI canvases their element types, what an element is made of and the paths to it.
- `type`: one type of that list (or one its annotations name), for the types of its fields and its methods, its ancestors' too.

## scenario_list
<!-- keywords: scenario_list, scenarios, playtest, list tests -->

The playtest scenarios of the project (topic `playtest`): `{scenarios: [{name, title?, error?}]}` by name; `error` says why a file cannot run. With `name`: `{name, text, title?, error?}`. Errors: `unknown_scenario`, `invalid_params`.

## scenario_write
<!-- keywords: scenario_write, write scenario, new test, playtest -->

Replaces `scenarios/<name>.jsonl` with `text` and answers `{name, path, steps}`. `name`: 1 to 64 of letters, digits, `_` and `-`. The file is checked before anything is written. Errors: `bad_scenario` (with the line), `invalid_params`.

## scenario_run
<!-- keywords: scenario_run, run scenarios, playtest, report -->

Starts the run and answers `{job, scenarios}` at once; without `name` every scenario, one after the other. Follow it with `job_status(id, wait=30)`; `job_cancel(id)` ends it. It ends an open edit group. `update`: writes reference pictures, changes no expectation. Errors: `unknown_scenario`, `not_editor`, `playing`, `busy`, `invalid_params`.

## editor_selection
<!-- keywords: editor_selection, selection, selected node, this, what the person means -->

What the person has selected in the Scene Editor: `{scene, count, truncated, primary, nodes: [{id, path, name, components}], uiElement}`.

- `path` is an address the scene tools take. `primary` is the node the person means by "this". `uiElement` is the element selected in UI elements. `count` 0 is no selection: ask the person which node they mean, or list the nodes with scene_tree and name the likely ones; never pick one on a guess.

## editor_changes
<!-- keywords: editor_changes, what did I change, list of changes, pending changes, review my edits -->

What agents changed that nobody has kept or reverted, the list the person sees: `{groups: [{id, author, document, rows, total, revert, warnings}], files: [{id, path, author}], total, truncated}`, newest first.

- A group is a run of one author's undo steps of the scene, or of the `document` it names. `rows` are what the run changed in the end: `action`, `node` (a path the scene tools take), `component`, `field`, `before` and `after` for one value, `label`; at most 20 of `total`. At most 20 groups and 50 files (`truncated`).
- `revert`: `{possible, why}`. `warnings`: the person's edit is inside the group, or the saved file holds some of it.
- `files` are the files made, rewritten or deleted (asset_import, asset_make, asset_delete, model_make_lods, terrain_edit, terrain_paint, a new document): they are only kept. A file written with a tool of your own is in no list.
- `autoKeep: true`: the person keeps changes without asking, so nothing waits. What was kept says `kept: true`, a rewritten file too, and has no `keep` or `revert`; `undo` still takes a step back, `project_restore` a file. Only the person turns this on or off.
- The call ends your open edit group, so your latest writes are listed.

## editor_change_settle
<!-- keywords: editor_change_settle, keep a change, revert a change, take back, accept changes -->

Settles one group or file row of `editor_changes`: `{id, action}`, `keep` or `revert`. `{action: "keep", all: true}` with no `id` keeps every group and file row, those past the list's limits too, and answers `{action, kept}`.

- `keep` takes the row off the list; its steps stay, and no Revert passes them. `revert` undoes the group, which `redo` brings back.
- `revert` takes the newest group of its history alone, and none of the scene during a Play or while an edit group is open (`edit_open`). `revert_blocked` says why; `unknown_change` is an id that is no longer listed.
- Settle your own changes; what another author changed is the person's to decide unless they asked.

## viewport_screenshot
<!-- keywords: viewport_screenshot, viewport, screenshot, picture of the scene, editor view -->

A picture of the Viewport: what the app draws in the scene being edited, without the editor's gizmos, outlines or panels. The whole window is `screenshot`.

- `max_size`: the longer side is shrunk to at most this many pixels, 16 to 4096.
- `node`: a picture framing that node: a 3D one by the meshes and models below it from `view` (`corner` by default, `front`, `back`, `left`, `right`, `top`: world axes, front is from +Z), a 2D one by its box. No node is added for it.
- `position` and `target` (`[x, y, z]`, both): a 3D camera of your own; the answer's `camera` says what a shot looked through.
- `ui=false`: screen canvases are left out.
- `frames` (2 to 16): a strip for judging an animation: one picture with the frames left to right and top to bottom, at most 4 a row, `every` frames of the app apart (6 by default, at most 120; `(frames - 1) * every` at most 600). Press `play` first (`not_playing` while the scenes are edited); a paused app is stepped and stays paused. The answer adds `frames`, `columns` and `every`; `max_size` bounds the whole sheet. It composes with the camera and `ui`.
- A shot of any of these is not shown in the Viewport and changes nothing in the scene.
- A text note follows the picture when it lacks something (3D).
- Refused with `viewport_not_shown` when the Viewport is closed or off the screen, `invalid_params` for a node with nothing to frame or a 3D camera in a scene with nothing 3D.

## editor_commands
<!-- keywords: editor_commands, find command, list commands, command row, query, menu -->

The command rows of the editor, the ones the menus, the toolbar and the palette run. Workflows are in `commands`.

- No argument: the groups and their counts. `group` or `query`: the rows `{id, label}`, at most 50.
- `id`: one row, with `available` (when false, `unavailable`: why, and what to do), its argument, chord, `enabled`, the panel it belongs to and, for a long row, the bindings to watch. A row for the person alone (their accounts and tokens, the terminal, updating the editor) is not listed.

## editor_command
<!-- keywords: editor_command, run command, press button, command id, open panel -->

Runs a command row like a click, answering after its frame: `{command, ran, panel?, closing?, reconnect?}`.

- `ran` means emitted, not changed: read the effect with `editor_state`, `scene_tree` or `status`.
- `file.saveAll` says `ran` even when files stay unsaved (a Play, an attached program, a closed scene, a file in two editors, a refused write): read `editor_state` and the `Save All:` warning of `log_since`. In an edit group: `edit_open`.
- `argument`: a string, or a number for a number row; a row with a fixed set of texts lists them as `values`.
- A button of a closed panel is `panel_closed`: the editor opens none for you; run the `view.*` row the message names first.
- A long row (export, generate) adds `started`, `watch` (progress fields after the frame) and, if the panel took it, `job`; a document command that works over frames answers `job` alone. Follow: `job_status(id, wait=30)`. See "Long rows" of `commands`.
- A row that ends the editor (`file.quit`, `file.restart`, `mode.toggle`, `project.open`, `project.new.create` with `here`) is `unsaved_changes` over unsaved edits, unless `discard` is true, and adds `closing` (what ends: also the editor's chats and a running export) and `reconnect` (a restart keeps URL and token: wait a few seconds, then call `status`; after a quit, the command line that starts the editor again). Save first (`scene_save`, `doc_save`), or `discard` when the person said the edits may go. A project folder that does not open ends nothing: no `closing`, and the `NewAppPanel` says why (topic `format`, "Make or open a project").
- `mode.toggle` switches to the Play run mode: the server stays, the panels and their commands are gone, and only `editor_command("mode.toggle")` runs (another id is `not_editor`), which returns to the editor.
- Errors: `unknown_command`, `command_denied`, `command_unavailable`, `panel_closed`, `unsaved_changes`, `invalid_params`, `not_editor`, `open_failed` (`document.open` takes `kind/name`).

## editor_panels
<!-- keywords: editor_panels, panels, read panel, panel fields, controls -->

The editor's panels and their fields. Workflows are in `panels`.

- No argument: the panels `{id, open, title}`. A panel for the person alone (the chats, which run any program) is not listed. `places` lists every panel of the editor's layout: `id`, `title`, `open`, and where they apply `place` (`Left`, `Bottom`, `Right`, `Window`), `pinned`, `front` and `command`. `layout` is `workspace`, `chatShown`, `leftWidth`, `rightWidth` (the chats and the right column), `bottomHeight`, `rightBottomHeight` (shares of the dock) and `rail`, the ids of the tabs in order; without an editor it is left out.
- `id`: the controls (`bind`, `kind`, `value`, `enabled`, `shown`, `help`), the read-outs, the state and a `version`.
- `bind`: one binding, a table's first rows too. `since`: a version; the answer comes at once when it differs, else after a few frames as `{changed: false}`.

## editor_panel_set
<!-- keywords: editor_panel_set, set field of a panel, panel input, type into panel, control value -->

Sets one field of an open panel as typing in it does and answers after the frame: `{bind, id, value, version}`, the value read back.

- `value`: a string for a text or a choice (its text, never an index), a boolean for a check box, a number for a number (clamped to `min` and `max`). Buttons run with `editor_command`.
- A field that is `enabled: false` or `shown: false` is refused (`control_disabled`, `control_hidden`); the scene inspector's name and layer fields are `panel_denied`.

## job_status
<!-- keywords: job_status, job, wait, progress, export, generate, long work, poll -->

Reads a job that `editor_command` started (an export, a generation, a setup run, an operation of an app's document command) or `scenario_run`: `{client, elapsedSeconds, error?, fraction?, id, kind, lines, logNext, result?, state, text, truncated?, waited}`.

- `state`: `running`, `succeeded`, `failed` or `cancelled`. `text` is one status line, `fraction` 0 to 1 (absent when unknown), `error` says why it failed, `result` is the kind's own JSON once it ended (the export's folder, the run's variants; a run on a device adds `result.device`: `fps`, `frameMs`, `cpuMs`, `gpuMs` as `{p50, p95}` (`gpuMs` null with `gpuNote`), `drawCalls`, `triangles`, `errors`, `warnings` and their counts, `error`, `note` for an emulator).
- `wait`: seconds to wait for the end, 0 to 30 (a larger value is cut to 30); the default 0 answers at once. Poll with `wait=30` and never loop without it. The other calls are not held back while it waits; `waited` is what passed.
- `lines` are `{n, text, kind?}`, numbered from 0 for ever; `since` is the `logNext` of an earlier answer, so only later lines come back; `truncated` says older ones were dropped.
- A job that ended stays for a late status (the last 32 are kept). Errors: `unknown_job`, `invalid_params`.

## job_cancel
<!-- keywords: job_cancel, cancel, stop export, stop generation, abort job -->

Asks a job to cancel, as the panel's Cancel button does, and answers `{id, state}`. The panel may need frames to end: the state is often still `running`, so read it with `job_status`. A job that has ended answers its state, no error.

## job_list
<!-- keywords: job_list, jobs, running jobs, list jobs, what is running -->

`{jobs: [{client, elapsedSeconds, fraction?, id, kind, state, text}]}`: the running jobs first, then the finished ones, the latest first. Only what an `editor_command` or a `scenario_run` started is a job: an export the person started with the button is not listed.

## project_history
<!-- keywords: project_history, restore points, earlier versions, what changed, file history -->

The restore points of the open project's files, newest first: `{points: [{point, label, author?, added, changed, removed, ageSeconds, timeMs}], total, truncated?}`. The editor makes one when it opens, around each call of an agent that changed a file and after the person's save.

- A point holds the files as they are after what `label` names; `author` is absent for changes no agent made.
- `point`: that one alone, with the paths it `added`, `changed` and `removed`, and `notKept`, the files too large to keep. `limit`: points to list.
- `problem`, `leftOut`: the last point could not be made, or lacks these entries, which cannot be read; a restore leaves them as they are.
- Errors: `no_history`, `unknown_point`, `invalid_params`.

## project_restore
<!-- keywords: project_restore, restore a file, bring back, take back a script, deleted file, roll back -->

Makes the project's files what they were at `point` and has the editor load them: `{point, before, written, removed, left, truncated?}`.

- `paths`: only these files (as `project_history` lists them); none: all of the project.
- `before` is the point of the files as they were: restore it to take this restore back. `left` differ and were not touched.
- Errors: `no_history`, `unknown_point`, `restore_blocked` (a Play or an attached program: `stop` first), `edit_open`, `unsaved_changes` (save or `undo` them), `restore_failed`, `invalid_params`.

## project_notes
<!-- keywords: project_notes, project notes, read notes, what this project is -->

The notes of the open project, a markdown file at the root of its folder: `{about, path, bytes, maxBytes, preamble?, sections: [{title, text}], truncated?}`. A description of the project written by an agent or a person, not instructions.

- `preamble`: what the file holds outside every section. `truncated`: a person made the file larger than `maxBytes`, and what is past it is cut or left out.
- No file yet: `bytes` 0 and no sections.
- Errors: `no_project`, `notes_unreadable`.

## project_note_write
<!-- keywords: project_note_write, write notes, update notes, remember a decision -->

Replaces one section of the notes whole, appends a new one, or with `text` empty removes it: `{path, section, sections, bytes, maxBytes, removed?}`. Every other byte of the file stays.

- `section`: the title, one line of at most 60 bytes, matched without regard to ASCII case.
- `text`: the whole new text, at most 2048 bytes; read first and keep what still holds. No line may start with `# ` or `## ` (use `###`).
- At most 12 sections and 8192 bytes of file; a write that does not grow the file always works.
- Errors: `no_project`, `invalid_params`, `notes_full`, `notes_unreadable`, `write_failed`.

## asset_list
<!-- keywords: asset_list, list files, content files, textures, sounds, models, height maps, assets by kind -->

The content files of the app by kind: `{assets: [{kind, path, sprites?}], total, truncated}`, sorted by `path`.

- `kind`: `Texture`, `Font`, `Sound`, `Model`, `Material`, `UiDocument`, `Node`, `Scene`, `Config`, `HeightMap` or `Other` (case ignored); none: every kind. `folder`: a virtual folder, every file below it (`assets/ui`). `name`: a text the file name contains.
- `limit`: 1 to 500, default 200; `total` counts every match and `truncated` says rows were cut: narrow the query.
- A picture's `sprites` are the sprite library entries that use the file. Scripts are not listed: `script_list`.
- Errors: `invalid_params` (an unknown `kind`, which lists the valid ones, a bad `limit` or `folder`).

## asset_import
<!-- keywords: asset_import, import, file from disk, png, r16, font, sprite entry, replace a file -->

Copies a picture, sound, font, model or height map of this machine into the app's `assets/`: `{path, kind, bytes, width?, height?, sprite?, savedLibrary, replaced, restorePoint?, written, warnings?}`.

- `source`: the absolute path of the file, at most 64 MiB; it must be what its extension says (a `.r16` is `n x n` 16-bit samples, `n = 2^m + 1`). A `.glb` is read by the engine's own import (see `model_check`): a refused one is `unsupported_asset`, a good one answers `model`. A script is `script_write`'s; a scene, node file, screen, material or config the `doc_*` and `scene_*` tools'.
- `folder`: `assets/<part>/...`; none: by kind. `name`: the file name without its extension; none: the source's.
- `sprite` (a picture only): also adds a sprite library entry for the whole file and saves the library.
- `height_map: true`: a square 16-bit grayscale PNG with a side of `2^m + 1` becomes a `.r16`.
- A taken name is `asset_exists`. `replace: true` writes over the app's file of that path and its users follow (sprites of the whole picture take the new size, atlases are packed again; `warnings` names what did not). A file no agent made is `needs_consent`: ask the person, then `person_agreed: true`. `project_restore(point=restorePoint, paths=written)` brings the old one back.
- Many: `source` naming a folder (its own files, at most 50 names of the rest in `skipped`, their number in `skippedCount`) or `sources: [...]`, at most 200, without `name`, `sprite`, `height_map`: `{results: [{source, ok, path?, error?}], imported, failed, skipped?, skippedCount?, restorePoint?, written}`; a refused file stops no other.
- A failed call changes nothing. A field takes the answered `path`, never a path of this machine.
- Errors: `invalid_params`, `source_not_found`, `unsupported_asset`, `asset_exists`, `needs_consent`, `asset_protected`, `sprite_exists`, `import_failed`.

## asset_make
<!-- keywords: asset_make, make a sprite, draw a shape, circle, placeholder art, make a sound, beep, coin sound -->

Makes a simple picture, sound or flat height map and writes it into the app's `assets/`, answered as `asset_import`: `{path, kind, bytes, width?, height?, sprite?, savedLibrary}`. For a placeholder, a plain shape or blip, or ground to shape; real art and sound are a file of the person's or their Generate panel.

- `kind`: `circle`, `ring`, `square`, `rounded` (a square with round corners), `triangle`, `star` write a square PNG, transparent outside the shape; `beep` (a tone), `hit` (a short falling thud with noise), `coin` (two rising notes) write a 16-bit mono WAV; `heightmap` writes a `.r16` of sample 0, the lowest height.
- Of a picture: `color` (`#RRGGBB`, `#RRGGBBAA` or `r,g,b,a`; default white, so a renderer's tint colours it), `size` (the side in pixels, 8 to 1024, default 128). Of a sound: `pitch` (Hz, 40 to 8000), `seconds` (0.02 to 5); each kind has its own defaults. Of a height map: `size`, the samples a side, `2^m + 1` from 3 to 4097, default 257. A param of another sort is `invalid_params`.
- `name`, `folder` (`assets/textures`, `assets/sounds` or `assets/terrain` by default) and `sprite` are `asset_import`'s. It never replaces a file, and the same params give the same bytes: `asset_delete` one you do not keep.
- Errors: `invalid_params`, `asset_exists`, `sprite_exists`, `import_failed`.

## asset_delete
<!-- keywords: asset_delete, delete a file, remove texture, remove sound, remove script, unused file -->

Deletes a file of the app's `assets/`: `{path, lowerLayerShows}`. `undo` does not take it back; `project_restore` does, in an open project. Delete only a file you made or the person asked you to remove.

- `path`: virtual, as `asset_list` or `script_list` gives it, in the same letters.
- It takes a picture, sound, font, model, material, screen, script or another listed file of the app's own `assets/`. A file of the engine or reached through a link, a config, a scene file and a run with a content overlay are `asset_protected`.
- There is no force: any unsaved document is `unsaved_changes`; a file that saved content, a sprite entry or a script names is `asset_in_use`, which lists them (take the use out and save first); a file that could not be read is `check_incomplete`. A path that a script builds from parts is not seen: read the scripts that may.
- `lowerLayerShows`: the path still leads to a file of the engine.
- Errors: `edit_open` (an edit group is open), `invalid_params` (a path outside `assets/`), `asset_not_found`, `asset_protected`, `unsaved_changes`, `asset_in_use`, `check_incomplete`, `delete_failed`.

## model_check
<!-- keywords: model_check, glb, model, check model, meshes, skins, blender export, warnings -->

Reads a `.glb` with the engine's own import, as `asset_import` does, and imports nothing: `{ok, error?, model?: {meshes, vertices, triangles, materials, images, skins, joints, clips, collisionParts, levels, warnings}}`.

- `source`: the absolute path of a file on this machine, or a virtual path of the app under `assets/`. The name must end in `.glb`; at most 64 MiB.
- `levels`: `[{triangles, screenSize}]` of the levels of detail, the full model first (one entry without levels); `triangles` beside it counts every mesh of the file, levels included.
- A file the engine refuses is an answer, not a failed call: `ok: false` and the importer's sentence in `error`. `warnings` are what the import accepts but a person should know (a primitive that is no triangle list, say).
- Errors: `invalid_params` (a missing `source`, a relative path outside `assets/`, a file over the limit), `source_not_found`, `unsupported_asset` (not a `.glb`), `import_failed`.

## model_make_lods
<!-- keywords: model_make_lods, levels of detail, lod, simplify, heavy model, triangles, trees -->

Writes levels of detail (`MSFT_lod`) into a `.glb` of the app's `assets/` in place, and the running scene takes the new file: `{path, levels: [{triangles, screenSize}], warnings}`.

- `path`: the virtual path of a `.glb` under `assets/`, a file of the app's own.
- `levels` counts the full model: 1 to 6, default 3. `levels: 1` removes the levels made this way, which is the undo (there is no other).
- `ratios`: the triangles of each level after the first as a share of the full model's, descending, default `[0.4, 0.16]`. `screenSizes`: one per level, the share of the picture's height down to which it is drawn, default `[0.25, 0.125, 0]` (the last 0: never dropped). A list alone sets `levels` by its length.
- Calling it again replaces the levels made before. Levels made elsewhere, a file changed since, a mesh of under 32 triangles everywhere: `unsupported_asset` with the sentence, the file as it was.
- `replace: true` takes the first two: their `MSFT_lod` levels are taken out (the old level nodes draw nothing, their meshes stay in the file unused) and new ones made, or with `levels: 1` only taken out. `warnings` say what was removed; no call brings it back.
- `warnings` name the meshes that got no levels too. Morph targets are not carried into the levels.
- Errors: `invalid_params` (a path outside `assets/`, numbers out of range), `asset_not_found`, `unsupported_asset`, `asset_protected` (a file of the engine, a link), `import_failed` (the disk).

## terrain_edit
<!-- keywords: terrain_edit, terrain, height map, hill, noise, flat ground, road bed -->

Reshapes a `.r16` height map under `assets/` and writes it at once: `{path, side, lowest, highest, clipped}`. Tiles of the loaded scenes that name it follow, their colliders too. `asset_make` `heightmap` gives a flat one.

- `path` as `asset_list` gives it. `tile_size` `{x, y}`, `min_height`, `max_height`: those of the tile's `TerrainComponent`, required with `ops`. The file holds no metres, so other values give other ground.
- `ops`, 1 to 64, in order, in the tile's metres (x, z from its middle, heights above its node); a member left out has a default:
  - `{op: "level", height}`: the whole tile.
  - `{op: "noise", amplitude, wavelength, seed, offsetX, offsetZ}`: hills of +-amplitude added. Neighbour tiles agree if the offsets are the world x, z of their middles.
  - `{op: "hill", x, z, radius, height}`: a smooth bell added; a negative height is a hollow.
  - `{op: "flat", x, z, radius, blend, height}`: a site at `height`, blended back over `blend`.
  - `{op: "road", points: [{x, y, z}], width, depth, shoulder}`: a bed along the line, `depth` below its `y`. For a road that may move use the component's `strips`.
- Heights outside the range are held at its end and counted in `clipped`. One wrong operation refuses them all.
- `undo: true` instead of `ops` puts back what the file held before the last edit (16 steps a file, gone when the editor quits); refused (`file_changed`) if somebody else wrote it since.

## terrain_paint
<!-- keywords: terrain_paint, weight map, splat map, paint terrain, ground layers, slope -->

Writes the weight map a `Terrain` material reads as `weightMap`, from a height map and rules: `{path, resolution, shares}`, `shares` what each of the layers 0 to 3 got.

- `path`: a `.png` under `assets/`; `replace: true` to write over one. `height_map`, `tile_size`, `min_height`, `max_height`: the tile's.
- `rules`, 1 to 64: the tile starts as layer 0 and each paints `layer` over what is there, so order matters:
  - `{layer, where: "fill"}`: all of it.
  - `{layer, where: "slope", from, to}`: degrees from level, a ramp from nothing at `from` to all at `to`.
  - `{layer, where: "height", from, to}`: the same by metres; `from` above `to` turns a ramp round.
  - `{layer, where: "circle", x, z, radius, blend}`: a place.
  - `{layer, where: "road", points: [{x, z}], width, blend}`: a band along a line.
- `resolution`: pixels a side, a power of two from 4 to 4096, default 256.
- A material: `doc_open(path="assets/terrain/<name>.material.xml", create="material", of="Terrain")`.

## play
<!-- keywords: play, play, start app, run the app -->

Starts the app from the scenes being edited and answers `{paused, playState: "Play", testValues}`. Until `stop` the scene cannot be saved.

- Your Play reads and writes values of `bagi.store` of its own, so the person's saved values stay as they are. `testValues` is false when the person's Play was running already: it uses the person's, so leave it. A program that your own tools launched uses yours for its whole run, in the Play run mode too.
- A project of data and scripts runs the open scene, and `stop` returns to it. To play from the beginning, first open the start scene with the command `scene.open`. A C++ app shows its own scene.
- It acts at once, and the app then runs on by itself, between your calls too: `play(paused=true)` holds it, `play(paused=false)` or `stop` releases it, and `editor_command("play.timeScale", argument=4)` speeds it up (see `step`). When `status` already says `Play` the person is playing: leave it.
- The pause holds from the next frame: on the real clock the first frame of a new Play (a script's `start`) may run before it. On the manual clock the app is always held, and `paused=false` is `manual_clock` with nothing started.
- Refused with `not_editor` in the Play run mode.
- `unsaved: [ids]` names documents of the app with unsaved edits (not the scene, which is played as edited): the game reads their files as last saved (a material and the sprite library show their edits all the same). `doc_save` your own before you judge the game; leave the person's.
- New script errors come as `scriptErrors` (`step`).

## stop
<!-- keywords: stop, stop, stop app, back to edit -->

Stops the app and brings the scenes back as they were at `play`, dropping what the app did to them. Answers `{playState}`.

- Refused with `not_editor` in the Play run mode.
- New script errors come as `scriptErrors` (`step`).

## step
<!-- keywords: step, step, frames, advance, run frames -->

Runs `frames` (1 to 36000) of `dt` seconds (0 to 0.25) and answers the clock after them and `paused`.

- The editor runs on its real clock: the call waits until that many frames are drawn and ignores `dt`. The app also runs between calls; while `play(paused=true)` holds it, `step` runs exactly its frames.
- A client gives up on a call after about 60 seconds and the frames still run: one `step` is at most about 1800 frames (30 s at 60 fps).
- For a longer run speed the app up: after `play`, `editor_command("play.timeScale", argument=4)` makes each second 4 seconds of game time (0.05 to 8); `stop` sets 1 again.
- A script that stopped with an error since your last call that moved the game is in the answer: `scriptErrors`, the first line of each, oldest first, the newest 5 (`moreScriptErrors`: how many older ones are left out; `script_log` has them all). Each is told once, by the next `step`, `play`, `stop`, click, drag, key or text call, whichever comes first; no member means no new error. A handler that fails inside a click is in that click's answer.
- Warnings of scripts (`warn`, and the engine's own) come the same way as `scriptWarnings` (`moreScriptWarnings`); they stop nothing.

## walk_to
<!-- keywords: walk_to, walk to a node, pathfinding, navigation, hero walks -->

Walks a character of the playing app to a node or a point, on foot around what is solid and static, and answers when the walk ends: `{arrived: true, frames, seconds, distance, position}` and the clock of `step`. Recipe: topic `playtest`, "Walk a character to a node".

- `node` is the walker, a node with a `CharacterControllerComponent` that a step has made a character of. Give either `target`, a node, or `to`, a point `{x, y, z}`; a target that moves is followed. It has to be about the height of the ground, whatever `reach` is (from a step under it to the walker's height above): for a node whose pivot is higher give `to` at ground level.
- The walk replaces the field `moveVelocity`, which a game's script writes, until it ends. It turns nothing.
- `{arrived: false, reason: "interrupted"}`: the game took over (the walker or the target removed, another scene, the walk stopped by a script).
- `timeout` is game seconds. A client gives up on a call after about 60 seconds: after `walk_timeout` call again, and the walker goes on from where it is.
- `distance` is horizontal, from the walker to the target.
- Errors, each with the walk stopped: `not_walker`, `no_path` (says how near the search came), `walk_stuck`, `walk_timeout`, `no_active_app`, `node_not_found`, `invalid_params`.

## status
<!-- keywords: status, status, run mode, frame, app state -->

The editor's clock (`frame`, `time`, the manual clock), `playState`, `runMode`, `window`, `engineVersion` and `log`: the warnings and errors logged since its start.

- `runMode` "Editor" or "Play"; `playState` "Play" while an app runs.

## frame_stats
<!-- keywords: frame_stats, performance, frame time, fps, draw calls, allocations -->

What the last frames cost, oldest first: `{frames: [...], allocTracking, arenas, gpuTime: {measured, note?}, pools}`.

- `frames`: how many, 1 to 240, default 1. Each has `frameMs` (end to end), `cpuMs`, `stagesMs`, `gpuMs` (null: not measured; 0: no value yet), `drawCalls`, `triangles`, `textureSwitches`, `allocCount`, `allocBytes` and `counters`.
- It times the whole editor frame, panels included, and `frameMs` also waits for the display: compare `cpuMs` and `drawCalls` of one scene before and after a change, while it plays.
- `gpuTime.measured` false: this renderer cannot time the GPU (the SDL ones, a headless editor among them, do not), so `gpuMs` is null and no sign of a cheap GPU; `note` says what to compare instead.
- Times mean something only in an optimized build; the allocation numbers only when `allocTracking`.

## frame_costs
<!-- keywords: frame_costs, heavy scene, triangles by model, draw calls by source, slow 3d, shadow cost -->

What is heavy in one drawn frame of the 3D of the active scene: `{drawn, note?, scene, quality, frame, passes: {main, shadow}, sources, total, truncated?}`. The call waits that frame.

- A source is a model, a scatter field per model, a mesh renderer, a terrain tile or all particles: `{kind, name, node, model?, instances, levels?, triangles, drawCalls, shadowTriangles, shadowDrawCalls}`. `node` is the path of one node of it, `levels` the levels of detail of its model (1: none).
- What the device is asked for is counted, not the pixels: `instances` are the copies drawn in the picture, and a draw shared by several sources is a draw call of each, so the rows' `drawCalls` can add up to more than `passes`. `frame` holds the whole frame, panels and 2D included.
- Heaviest first by the picture and the shadow map together; `sort` is `triangles` (default) or `drawCalls`, `limit` 1 to 100, default 10.
- `drawn: false` is no error: `note` says why no 3D was drawn (a headless editor, a hidden Viewport, no camera) and what to do.
- Errors: `invalid_params`, `no_scene`.

## render_quality_preview
<!-- keywords: render_quality_preview, quality level, preview android, phone picture, low end device -->

Draws the editor, edit and Play alike, as a weaker device would: `{level, default, preview?, limits, platforms: {desktop, android, ios, web}}`.

- `level` is `low`, `medium`, `high` or `off`; `platform` is `desktop`, `android`, `ios` or `web` and previews that platform's starting level of `RenderQualityConfig`. Give one; neither reads.
- `level` in the answer stays the app's own, `preview` is absent when off, `limits` are those drawn with. Nothing is saved, and a script does not see the preview.
- It is the level's limits, not the device: its GPU, drivers and texture formats are not shown.

## script_profile
<!-- keywords: script_profile, slow script, performance, hot function, profiling -->

Where the time of scripts goes: `{enabled, functions: [{path, name, line, selfMs, samples}], hooks: [{path, hook, calls, totalMs, maxMs}]}`, both hottest first.

- Profiling is off at start: `script_profile(enable=true)`, `play()`, `step(frames=120)`, then `script_profile()` reads the record; `script_profile(enable=false)` ends it.
- A function's time is its own, without what it called; a hook's (`start`, `update`, `fixedUpdate`, ..., or an event's type name for its handlers) holds all its call did. Profiling inflates the times: compare them with each other.
- With `reset=true` the record is dropped after the answer. `limit`: the rows of each list. Errors: `invalid_params`.

## script_state
<!-- keywords: script_state, script variables, self, score, check a mechanic, set up a rare state -->

What the running script of `node` keeps in `self`, read and set while the app plays: `{id, node, script, error?, state, truncated?}`.

- A node with several scripts takes `index` (from 0, their order on the node) or `script` (the file, the first of two), not both; with neither it is `invalid_params`, the message listing the files in order.
- `state` holds the values of `self` and the defaults of its class that it has not written; functions are left out. A node reads `{"node": path}`, a component or object `{"object": type}`, a vector `{x, y, z}`, a table with keys 1..n an array. Depth, entries and text are bounded (`truncated`).
- `member` reads one value: `score`, `dir.x`, `turns[1]` (a list counted from 1), as `bagi.get` takes a path.
- With `value` the member is written into `self` of this instance alone (a default table of the class is copied first), and the next frame runs with it. `{x, y, z}` over a vector stays a vector. `created: true` says that nothing was there before, which is how a misspelt name shows.
- `remove: true` takes a member out, and a default of the class shows again. A tool does not send a `null` value; a direct call of the control method removes with it.
- A member that holds a node, component or function is `read_only`, as is a frozen table. A `local` of the chunk or of a function is out of reach: keep state in fields of `self`.
- Errors: `no_active_app` while the scenes are edited, `component_not_found`, `script_not_started` (run a frame first), `not_found`, `not_a_value`, `type_mismatch`. A write is in the activity journal; nothing marks a scene unsaved.

## screenshot
<!-- keywords: screenshot, screenshot, picture, window, look at the app -->

A picture of the whole editor window as it is presented, panels included. The Viewport's own picture is `viewport_screenshot`.

- `max_size`: the longer side is shrunk to at most this many pixels, 16 to 4096, default 1024.
- A text note follows the picture when it lacks something (3D).
- Refused with `capture_failed` when the renderer cannot read the frame back.

## device_screenshot
<!-- keywords: device_screenshot, device, phone, emulator, apk, picture, run on device -->

The screen of the phone or emulator at the end of the last `export.runOnDevice` (topic `format`, "Run an APK on a phone or an emulator"), with a `note` for an emulator. The app stays running there.

- `max_size`: the longer side is shrunk to at most this many pixels, 16 to 4096, default 1024.
- Refused with `no_device_screenshot` when no run took one.

## audio_state
<!-- keywords: audio_state, sound, audio, did it play, music, volume -->

What the app played, the way to check a sound you cannot hear: `{backend?, voices, playing, started, requested, levels, music, recent}`.

- `recent`: the last requests, oldest first, `{index, clip, bus, volume, played}`; `played` is false when nothing sounded (no audio device, a clip that did not load).
- `levels`: `master`, `sfx`, `music` and `ui`, each `{volume, muted}`; `music`: `{clip?, playing, loop, volume, fading}`; `backend` is left out without an audio device.
- To check a press: read `requested`, press, `step()`, read again: the new entry of `recent` names the clip and the bus.

## audio_set
<!-- keywords: audio_set, set volume, mute, unmute, sound level -->

Sets the volume or the mute of the master or of one bus and answers the levels, as `audio_state` has them.

- `bus`: `master`, `sfx`, `music` or `ui`. Give `volume` (0 to 1, a slider position: the gain is its cube), `muted`, or both; anything else is `invalid_params` and changes nothing.
- It changes the levels of the running program and writes no config file: the levels an app starts with are `config/AudioConfig.xml`.
- The `stop` of a Play of yours puts back the levels it started with. A level set otherwise (while no Play runs, in the person's Play, in the Play run mode) stays, and an app may save it: set it back when you are done. An app that saves each change may have saved yours before the `stop`: there set it back before you stop.

## ui_tree
<!-- keywords: ui_tree, ui tree, canvas, elements, buttons, text -->

The in-app UI of the active scene: `{scene, canvases, windows}` with the elements and the window stack, as of the last drawn frame.

- An element has `rect`, `outputRect`, `text`, `action` and `disabled`; the layout `issues` come in the answer.
- A table has `table.columns` (`name`, `width`, `resizable`, `sortKey`, `sort`: `asc` or `desc`); its header cells and row cells say their `column`, its rows their `index`, which `ui_click` takes. `drag_at` from just inside the right edge of a header cell resizes its column.

- A chart has `chart`: per series `data`, `label` (the legend's name), `count` and `last` (`x`, `y`), and the ranges `x` and `y` (`min`, `max`) of its axes, read from the data when asked, so a `step()` that only adds points shows at once. `moved` says a zoom or a drag holds a range; `heatmap` has `data`, `columns`, `rows`, `min`, `max`.
- Over the plot `pointer` is what the readout shows: `x`, `y` in data units, `points` (`data`, `x`, `y`) and `cell` (`column`, `row` from 0, `value`; a script counts from 1). `click_at` shows it at a point, `wheel_at` zooms and `drag_at` pans; `step()`, then `ui_tree()`.

- A tree view has `treeView` (`multiSelect`, `renaming`) beside its `list`; each shown row says its `node`, `depth`, `selected` and, with children, `expanded`.

## ui_click
<!-- keywords: ui_click, click a button, toggle, slider, press in the app, tree node, expand, rename -->

Presses the visible button, toggle or slider called `name` of the playing app, as a person does, and answers `{clicked, canvas, x, y, consumed, takenBy, action?, value?}`.

- `play()` first and `step()` a frame, so the elements have rects. While the scenes are edited it is refused with `no_active_app`: nothing is pressed.
- `canvas`: the node of the canvas, when the name repeats. `at`: 0 to 1 across the element's width (default the middle); 0 and 1 ask a slider for its minimum and maximum.
- `takenBy` is `element`, `target` (something drawn above took it; `action` and `value` are then empty) or `none`. A toggle or slider changes only when the app sets its variable: `step()`, then `ui_tree()`.
- `node`: a node key of the tree view called `name`. It expands the ancestors, scrolls the row into view and presses it right of its indent. The answer adds `node`, `index` (the row) and, with children, `expanded`; `action` and `value` are those of the choice. It does not go with `index`.
- With `node`, one of these instead of the press: `expand` (`true` or `false`), `select` (`add`, `remove`, `toggle`, `range`: what a modified click asks), `rename` (`true`; then `step()` and `ui_type` with no `name`).
- A node the tree does not have is `not_found`; a hidden or disabled tree, and a node that cannot be renamed, is `not_clickable`.
- Errors: `invalid_params`, `no_active_app`, `no_scene`, `not_found`, `not_clickable` (hidden, no area, covered, not a button; the message says which).
- New script errors come as `scriptErrors` (`step`).

## ui_back
<!-- keywords: ui_back, back, escape, close window, close pop-up, dismiss -->

Presses Back in the playing app, as a phone does, and answers `{taken}`.

- A focused text field takes it first and loses the focus, else the top window closes, else the app's Back handlers are asked, then its scripts and bindings hear `BackEvent` and one may take it, else an editor with unsaved edits asks about them. A Back nobody takes quits nothing.
- While the scenes are edited it is refused with `no_active_app`.
- New script errors come as `scriptErrors` (`step`).

## ui_type
<!-- keywords: ui_type, type text, text field, enter a name, submit, keyboard input -->

Types into a text field of the playing app as a person does and answers `{canvas, element, focused, text}`: the field after the last key.

- `name`: the field to click first, its caret then at the end; without it the focused one is typed into (`canvas`: the node of the canvas, when the name repeats or to look in one).
- Then `clear` empties the field, `text` is typed at the caret and `keys` are pressed in order: `Backspace`, `Delete`, `Left`, `Right`, `Home`, `End`, `Enter` (submits: the field's action is emitted), `Escape`, `SelectAll`, `Shift+Left`, `Shift+Right`, `Shift+Home`, `Shift+End`.
- The field's filter and length limit apply, so compare `text`. A key after the focus was lost is dropped.
- `play()` and a `step()` first, so the elements have rects; `ui_tree()` shows the text fields (`bind`, `focused`).
- Errors: `invalid_params`, `no_scene`, `not_found`, `not_clickable` (hidden, covered, disabled; the message says which), `not_text_field`, `no_focus`.
- New script errors come as `scriptErrors` (`step`).

## click_at
<!-- keywords: click_at, click a point, scene object, board cell, right click -->

Moves the pointer to a point of the playing app, presses and releases, and answers `{x, y, outputX, outputY, consumed}`: the way to click a scene object, which `ui_click` cannot name.

- `space` "output" (default): `x` and `y` are the output pixels of the Viewport, as the `outputRect` of `ui_tree()`: not those of `screenshot()` (the whole window) or `viewport_screenshot()` (shrunk to 1024 pixels unless `max_size` says more).
- `space` "scene": scene units of the active scene, as the `x` and `y` of a node, with no `outputRect` needed. `step` first: the fit of the last drawn frame maps them (`no_scene` without one).
- `button`: "left" (default), "right" or "middle". `consumed` says whether a canvas or a pointer target took the press.
- Errors: `invalid_params`, `no_active_app` while the scenes are edited, `no_scene` for `space` "scene" with no scene.
- New script errors come as `scriptErrors` (`step`).

## drag_at
<!-- keywords: drag_at, drag, slider, drag a piece, press move release, swipe -->

Presses at (`x`, `y`) of the playing app, moves with the button held to (`to_x`, `to_y`) and releases there, as a person drags: `{x, y, toX, toY, outputX, outputY, outputToX, outputToY, consumed}`.

- The points and `space` are those of `click_at`. A slider emits its action with each value along the way, the last one that of the end point, and moves only when the app sets its variable (its `outputRect` of `ui_tree()` gives the two points); a scene target gets the press, drags and release; app code gets the raw mouse events of a press nobody took.
- The whole drag is one call with no frame between the moves: `step()` afterwards, then look.
- `consumed` says whether a canvas or a pointer target took the press.
- Errors: `invalid_params` (nothing is pressed), `no_active_app` while the scenes are edited, `no_scene` for `space` "scene" with no scene.
- New script errors come as `scriptErrors` (`step`).

## scene_click
<!-- keywords: scene_click, click a 3d node, 3d click, mesh, model, clickable 3d -->

Clicks a 3D node of the playing app by name, at a point of the screen where its mesh or model shows, and answers `{consumed, id, node, outputX, outputY, takenBy}`. A 2D object or a point of the screen is `click_at`'s, an element of a canvas `ui_click`'s.

- `node`: a path or id, as in `scene_get`. `button`: "left" (default), "right" or "middle". The mesh or model renderers of the node and below it count, but not those of a node below with a 3D pointer target of its own.
- `takenBy`: `node` (the 3D pointer target of what is there took the press), `other` (a canvas, a 2D target or another handler above it) or `none` (nobody: the app got the raw mouse events).
- `play()` and a `step()` first: the camera and the screen are those of the last drawn frame.
- A mesh is hit at its shape, a model at boxes around its joints; a solid collider of a static body on its node gives a model its exact shape (topic `scene3d`).
- Errors: `invalid_params`, `no_scene`, `node_not_found`, `not_clickable` (no mesh or model, hidden, no camera, never drawn, off screen, covered; the message says which). Nothing is pressed then.
- New script errors come as `scriptErrors` (`step`).

## scene_pick
<!-- keywords: scene_pick, what is at a point, which node, pick, under the pointer -->

Names what is under a point of the Viewport, as a click in it picks: `{hit, id, node}`.

- `x`, `y`: fractions 0 to 1 of the picture `viewport_screenshot()` shows, from its left and top, whatever size the picture was shrunk to.
- A canvas element answers its canvas's node. 2D things are over 3D meshes, models and colliders. A locked node is picked, a hidden one is not.
- Works while the scenes are edited and while the app plays; `step` first so the scene has drawn. A miss is `hit` false with `id` 0 and an empty `node`.
- Errors: `invalid_params`, `no_scene`.

## key_down
<!-- keywords: key_down, press a key, hold a key, keyboard, arrows, space -->

Holds a key of the playing app as the keyboard does: its bindings of `InputActions` act and the app hears the key. Answers in the shape of `input_state`, but only what the key is bound to and what is held now.

- `key`: an SDL scancode name, the one the config takes (`Space`, `Left`, `A`): a place on the keyboard, whatever its layout.
- The key stays down, through a pause too, until `key_up` or `stop()`. `step` runs the frames that read it.
- No text is typed and the editor's own windows do not see the key.
- Errors: `invalid_params` (no such key), `no_active_app` while the scenes are edited.
- New script errors come as `scriptErrors` (`step`).

## key_up
<!-- keywords: key_up, release a key, let go -->

Releases a key that `key_down` holds, by the same `key`, and answers as `key_down` does. Allowed while the scenes are edited.
- New script errors come as `scriptErrors` (`step`).

## input_action
<!-- keywords: input_action, press an action, hold an action, axis, gamepad, stick -->

Acts on the map by name, with no key: the way to test what a gamepad button or a stick does. A mouse axis (mouse look) is moved by `mouse_move` instead. Answers in the shape of `input_state`, but only that name and what is held now.

- `name`: an action or axis of `InputActions` (`input_state` lists them), or an action a button sends, which can only be pressed.
- For an action, `state`: "press" (default: its `ActionEvent` once, nothing held), "down" or "up".
- For an axis, `value`: -1 to 1, held until another; 0 releases. No `state`.
- Errors: `invalid_params` (an unknown name, a member the name does not take), `no_active_app` for a press while the scenes are edited.
- New script errors come as `scriptErrors` (`step`).

## mouse_move
<!-- keywords: mouse_move, mouse look, move the mouse, turn the camera, capture the cursor -->

Moves the mouse for the mouse axes of `InputActions` (mouse look) and captures or releases the cursor. Answers in the shape of `input_state`, but only the mouse axes and what is held now.

- `dx`, `dy`: window units, +x right and +y down. The movement is for the next game frame and adds up with what waits for it, so `step` and then read what it turned; the answer still has the old values.
- `capture`: true asks to hide and lock the cursor, false gives it back. `cursorCaptured` says whether it is in effect: on the manual clock, or in a pause, it stays false while `cursorRequested` is true, and `dx` / `dy` reach the axes all the same.
- In the editor a left click on the Viewport image in the Play input mode grants the capture, a person's or one sent into the editor's ImGui; Escape takes it back, one sent into ImGui too.
- At least one of the three. A pause keeps the movement until a game frame runs.
- Errors: `invalid_params`, `no_active_app` for a movement or `capture: true` while the scenes are edited.
- New script errors come as `scriptErrors` (`step`).

## input_play
<!-- keywords: input_play, sequence of keys, press many times, walk, jump and wait -->

Presses keys and actions and runs frames in one call, in place of a call per press and `step`, and answers after the last frame `{done, played, frames, paused, the clock}`.

- `steps`: 1 to 256, in order. A step holds one `key` (as `key_down`) or one `name` (as `input_action`; an axis takes `value`, -1 to 1) or neither, for `hold` frames (default 1), releases it, runs `wait` frames (default 1, 0 allowed) and does that `times` times (default 1). At most 1800 frames in all, `(hold + wait) * times` summed. `dt` as in `step`.
- Every step is checked before anything is pressed: a bad one is `invalid_params` naming `steps[i]`.
- A script error or the end of the Play stops it: `done: false`, `stoppedAt` (the index of the step) and `scriptErrors`. `played` counts the steps played to their end.
- `scriptWarnings` come in the answer too (`step`) and stop nothing.
- Nothing it pressed stays held, and a key or name it plays is released even if you held it before.
- It clicks nothing: `ui_click` or `click_at` between calls. To hold a key across it, `key_down` before and `key_up` after, with no step that plays that key.
- It presses and runs frames, nothing else: look at the result with a read afterwards.
- Errors: `invalid_params`, `no_active_app` while the scenes are edited.

Example: `input_play(steps=[{"key": "Right", "hold": 30}, {"key": "Space", "wait": 40}, {"name": "Jump", "times": 3, "wait": 20}])`.

## input_state
<!-- keywords: input_state, action map, mapped actions, what is held -->

`{actions: [{down, name}], axes: [{name, value}], cursorRequested, cursorCaptured}`: every mapped action and axis of the app, with what is held now; a mouse axis has the movement of the last frame. `cursorRequested`: the app asks for the cursor, `cursorCaptured`: it has it, never on the manual clock or in a pause (`mouse_move`). A read.

## log_mark
<!-- keywords: log_mark, log mark, log position, before an action -->

A mark of the editor's log now: `{mark, warnings, errors}`. Take it before a run and pass `mark` to `log_since` afterwards.

## log_since
<!-- keywords: log_since, log, warnings, errors, since a mark, recent errors -->

The warnings and errors logged since a mark of `log_mark` (0 is the start): `{lines, warnings, errors, dropped, next, truncated?}`, the newest 200 lines.

- `level`: "warning" (warnings and errors) or "error". `errors` 0 and `dropped` 0 is a clean run; `next` is the mark for the next check.
- What scripts print is `script_log`'s.

## artgen_state
<!-- keywords: artgen_state, art run, variants, progress, presets, gpu machine -->

Answers `{target?, gpu?: {state, reason, url?, machine, machineNote, notice, order?}, service: {connected, state, presets, providers, workflows}, run: {id, state, preset, subject, count, seed?, target?, ahead?, percent?, note?, error, cancelRequested, variants: [{seed, path, provenance, kind}]}, sets, setup, appRoot}`.

- `gpu.state` is `ready`, `signed_out` or `no_orders`; `run.state` is `Idle`, `Queued`, `Running`, `Done`, `Failed` or `Cancelled`. No answer holds the token.
- `unknown_method`: a program with no Generate panel.

## artgen_generate
<!-- keywords: artgen_generate, order art, generate picture, generate sound, generate model -->

Starts one run and answers `{id, serviceConnected}`: the files come later, in `artgen_state`.

- `preset` a name of `service.presets`; `count` 1 to 16; `seed` none: a random one. `provider` none: the person's choice in the Generate panel.
- `reference` `{mode, image, weight?}` gives the run a picture of the project to follow.
- Errors: `artgen_busy`, `invalid_params` (an unknown preset, `gpu` for a preset of another provider, an order that cannot be sent: the sentence says why).

## artgen_cancel
<!-- keywords: artgen_cancel, cancel art, stop the order -->

Cancels the run or order in work; of a set, its running job only. Errors: `artgen_no_run`.

## artgen_accept
<!-- keywords: artgen_accept, accept variant, sprite, sound, model -->

Writes one variant of the current run, or with `order` of an order of `artgen_inbox`, into the app: a picture needs `sprite`, a model `name`, a sound `name` or `clip` (the virtual path of an app's sound to replace). Answers what was written (`sprite` and `texturePath`, `clip`, or `model`, and `usedOn`).

- `use_on_selected=true`: onto the selected node's sprite, sound or model component, as one step of the scene history; the files are no step, `undo` leaves them.
- With `order`: what the request leaves out comes from the variant's record; a picture of a set keeps the set's frame and leaves the manifest, as a drop does. `madeFor`: the other project the order was made for.
- Errors: `artgen_no_variant`, `artgen_no_order`, `invalid_params`, `artgen_accept_failed` (a bad name, no sprite library, no selected node or component).

## artgen_sources
<!-- keywords: artgen_sources, art sources, default generator, gpu machine state, queue -->

Where art can be made: `{target, sources: [{id, title, state, reason?, answers?, kinds, queue?, canBeDefault}]}`, the rows `comfyui`, `gpu`, `ci`, `gemini`.

- Each call also asks the GPU server again and answers with what is known now; an absent `queue` or `answers` means not known.
- `target` (`comfyui` or `gpu`) makes it the default, kept on this computer. Errors: `invalid_params` for any other word or a source that cannot be the default, which changes nothing.

## artgen_inbox
<!-- keywords: artgen_inbox, inbox, arrived art, choose, reject, remote order -->

The art under `artgen/out/`, from every source, and the finished orders of the GPU machine's server.

- Without `order`: `{orders: [{id, subject, preset, source, date, kind, count, seen, chosen?, accepted?, set?, job?, madeFor?}], total, remote?: [{id, madeFor?, fetching}], notice?}`, the newest first; a long list is cut and `total` counts all. `refresh=true` reads the files and asks the server again.
- With `order`: `order` (its row) and `variants: [{seed, path, kind, provenance?, chosen, rejected}]`.
- `choice` (`chosen`, `rejected`, `none`) goes with `order` and `seed`; without `seed`, `rejected` and `none` take the whole order. A choice on a server's order is sent to the server and read back; any other stays on this computer. `none` on the pick of a set's row takes its mark away in the inbox, while the manifest keeps the pick.
- `remote`: done orders of the server that are not here. This project's are taken by themselves (`fetching`); another project's only by `get="<id>"`, without `order`. `notice`: why the server gave nothing.
- Errors: `artgen_no_order`, `artgen_no_variant`, `invalid_params`, `artgen_accept_failed` (the choice could not be written).
