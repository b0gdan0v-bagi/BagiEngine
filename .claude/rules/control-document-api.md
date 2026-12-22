---
paths:
  - "src/Modules/BECore/Widgets/ContentDocuments*"
  - "src/Modules/BECore/Widgets/DocumentControl*"
  - "src/Modules/BECore/Widgets/ContentSnapshot*"
  - "src/Widgets/ConfigEditor/ConfigDocument*"
  - "src/Widgets/TextureEditor/SpriteLibraryDocument*"
  - "src/Modules/BECore/Scene/SceneDocument*"
  - "src/Modules/BECore/Scene/NodeFileDocument*"
  - "src/Modules/BECore/Widgets/XmlFileDocument*"
  - "src/Modules/BECore/UI/UIFileDocument*"
  - "src/Modules/BECore/Renderer/Material/MaterialDocument*"
  - "src/Modules/BECore/Renderer/Material/MaterialEdits*"
  - "tests/BECore/MaterialDocumentTest.cpp"
  - "tests/BECore/DocumentControlMaterialTest.cpp"
  - "tests/BECore/UIFileDocumentTest.cpp"
  - "tests/BECore/DocumentControlUIFileTest.cpp"
  - "tests/BECore/NodeFileDocumentTest.cpp"
  - "tests/BECore/DocumentControlNodeFileTest.cpp"
  - "tests/BECore/DocumentControlSceneTest.cpp"
  - "tests/BECore/DocumentControlTest.cpp"
  - "tests/BECore/ConfigDocument*"
  - "tests/BECore/SpriteLibraryDocumentTest.cpp"
  - "tests/Fuzz/MemoryDocuments.h"
---

# The `doc_*` methods: content files edited as documents

`RegisterDocumentControl` (`BECore/Widgets/DocumentControl.h`, registered by `CoreManager`). The module and its rules: `src/Modules/BECore/Control/CLAUDE.md`.

| Method | Params | Result |
|--------|--------|--------|
| `doc_list` | `{kind?, scope?}` | `{documents: [row]}` sorted by `id` |
| `doc_open` | `{path}` | the row |
| `doc_get` | `{document, path, node?, component?, index?}` | `{document, path, value}` |
| `doc_set` | `{document, path, value, node?, component?, index?}` | `{dirty, document, path, value, warning?}`, the value read back |
| `doc_put` | `{document, path, value, node?, component?, index?}`, `value` any JSON | `{changed, dirty, document, path}` |
| `doc_list_insert` | `{document, path, at?, type?, value?, node?, component?, index?}` | `{at, dirty, document, path, size}` |
| `doc_list_remove` | `{document, path, at, node?, component?, index?}` | `{at, dirty, document, path, size}` |
| `doc_snapshot` | `{document, path?, node?, component?, index?}` | `{document, value}`: the whole document, or what the address names |
| `doc_save` | `{document}` | `{document, file, notes, persistent, warning?}` |

A **row** is `{dirty, file, id, kind, name, open, path, scope}`: a row of `editor_state` (`control-editor-api.md`) plus `open`, which says the methods that take a `document` reach it now, and `scope`: `editor` for the editor's own files (below `config/panels/` and the configs `EditorConfig`, `WidgetsConfig`, `FieldHelpConfig`, `PlayWidgetsConfig`; `IsEditorOwnedDocument`, a function of `path` alone), `app` for every other.

- **`doc_list`** merges the rows of `editor_state` with the files of every source by `id`; where both have one, the panel's row stays. `kind` (a kind name of `editor_state`) keeps one kind; `scope` (`app`, `editor` or `all`, the default; any other word is `invalid_params`) keeps one scope, so an agent that edits the app lists `app` and does not wade through the editor's panels.
- **`doc_put`, `doc_list_insert`, `doc_list_remove`** change more than a leaf, for a kind that opts in (the kinds below and the table "Which way each file is" say which; any other is `not_editable`, whose message names the way that kind has). `doc_put` replaces what `path` names (a leaf, an object, a whole list, an element) by the JSON, read as `scene_put` reads a snapshot (through reflection, strict, all or nothing: a refused call leaves no step and no mark); one step, `changed: false` and none when the value held is equal. It answers no value: `doc_get` / `doc_snapshot` read it. The list methods take `path` that **ends at the list**, as `scene_list_insert` does: `at` is a position (an insert takes one up to the size and the end without it, a remove requires it), `type` a class of the list's factory (looked up, never interned), `value` the new element as a file holds it (an object; a default element without it). `size` is what the list holds after. Each is one step with the client's name, like `doc_set`, and interns a new name as `doc_set` does.
- **Order of use.** `doc_open` takes the virtual path (the `path` of a row) and answers the `id` the other methods take as `document`. Opening an open document keeps its edits. There is no close for a client: a source says how long a document stays open. Code of the program that opened a document only to read it closes it with `ContentDocuments::Close` (no unsaved edits, and no window may hold it: the `content_validate` of a project does).
- **The address** inside a document is `path` and, for a kind with nodes, `node`, `component` and `index`, with the forms of the scene methods (`control-scene-api.md`, "Node ids"). Each kind says which it takes and answers the others with `invalid_params`; a wrong type, or `index` without `component`, is `invalid_params` for every kind.
- **Edit groups** (`control-scene-api.md`, "Edit groups") cover the scene's history alone. While another client's group is open `doc_set`, `doc_put`, `doc_list_insert` and `doc_list_remove` of a `scene` document are `edit_open`, and `doc_save` of a `scene` or `nodeFile` document is `edit_open` for everyone, the group's owner too; the other kinds pass.
- **Undo** (`control-scene-api.md`, "Undo, redo and history"): `undo`, `redo` and `history` take the id as `document`. A step of a `doc_set`, `doc_put` or a list method carries the client's name; one that changes nothing records none.
- **Edits** stay in the document until `doc_save`. `file` is the real file a save writes (the copy under `--content-overlay`); `persistent` is false where saved files live only as long as the program (a web page). `notes` are the writer's lines about what it could not keep as it was.
- **Names.** The documents are authored, so a name field (`PoolString`) takes a new text too, up to `ReaderLimits::kMaxPoolStringBytes` bytes and with no control character (the rule of `SetClientProperty`, shared with `scene_set`; `control-scene-api.md`, "Authoring mode").
- **Run mode.** Every method fails with `not_editor` outside the Editor mode: the documents are the editor's.
- `doc_list`, `doc_get` and `doc_snapshot` are quiet (`control-activity.md`).

## Codes

| Code | When |
|------|------|
| `not_editor` | The Play run mode |
| `invalid_params` | A param missing or of a wrong type; a `kind` that is none; a `value` that is no boolean, number or string; an address member the kind does not take |
| `unknown_document` | No source has the file, or no open document has the id |
| `unsupported_kind` | The path or id is of an `editor_state` row of a kind that has no source now (`config` and `library` without their panel's model) |
| `not_editable` | The file is known and takes no edit this way (a kind with no `Put`, `ListInsert` or `ListRemove` of its own, the scene's: `scene_put`, `scene_list_insert`); the message says why |
| `no_scene`, `node_not_found`, `component_not_found` | The scene and node file kinds (`no_scene`: the scene kind), as in the scene methods (`control-scene-api.md`) |
| `save_failed` | The file was not written; the document stays unsaved |
| property codes | `get` and `set`: those of `set_property` (`src/Modules/BECore/Reflection/CLAUDE.md`, "Reflection methods"); `interning` for a new name over the limit |

## The scene (kind `scene`)

`SceneDocumentSource` (`BECore/Scene/`, every build, registered by `CoreManager` ahead of any panel's source).

- **One document, the active scene:** `scene:<name>`, with the `path` and `file` of `SceneConfig`; `dirty` is `IsDirty()` of the scene edit history. It is open while there is an active scene, with no `doc_open`, which only names it by that path (`no_scene` without a scene).
- **Every other loaded scene is a row only:** `doc_list` has a `scene:<name>` for each scene of the app (`SceneManager::GetScenes()`, the same `path` and `file`), with `open: false` and `dirty: false` (the history is the active scene's alone); no scene active, no rows. `doc_get` and the rest of such an id are `unknown_document`, whose message names `editor_command scene.open`: switch the scene first (`view.scenes` opens the panel, `control-editor-api.md`), then the scene is the open document. `editor_state` lists only what has edit state.
- **The address** (`SceneDocumentAccess.h`): `get` and `set` need `node`, a path or an id (`control-scene-api.md`, "Node ids"). With `component` (and `index`) `path` is a property of it, with the values, refusals and codes of `scene_get` / `scene_set`, `enabled` included. Without one, `path` is `layer` (an `int32`) or `name` (read only: a write is `read_only`).
- **Snapshot:** without an address `{name, nodes}`, the live tree with its generated nodes; a node; with `component` its fields; with `path` what it names (past lists and objects: `not_a_value`).
- **A write** is one step of the scene edit history and joins no other, as `scene_set`'s is: an undo takes it back, with the unsaved mark (the `undo` method of `control-scene-api.md` does it for the scene too). The value held already is no step; a change the history cannot capture marks the scene unsaved until a save. No `SceneNodeEditedEvent`: the Scene Editor would mark a change no undo clears. A generated node, or one below it, is written with no step and no mark. The editor's Locked and Hidden flags stop nothing. The touch is that of `scene_set` / `scene_set_node`.
- **A canvas rect of a node-file instance** written by a client is saved by a scene save as the instance's override; after an undo or a redo the Scene Editor takes it as a pending rect of the node file instead.
- **`doc_put`, `doc_list_insert`, `doc_list_remove`** are `not_editable` for it: `scene_put`, `scene_list_insert` and `scene_list_remove` do that, with the touch record.
- **`doc_save`** is the save of `scene_save` ("Saving" there), written also with nothing unsaved; the Scene Editor clears the unsaved mark on its event. Node files and the UI rects that wait for them are not written.

## Node files (kind `nodeFile`)

`NodeFileDocumentSource` (`BECore/Scene/`, every build, registered by `CoreManager`); a document is a `NodeFileDocument` (`src/Modules/BECore/Scene/CLAUDE.md`, "Node file documents").

- **Files:** every loaded XML config whose root is `<node>`, and the open documents; the id is `nodeFile:<ref>`, `ref` as a `<node ref>` writes it.
- **`doc_open`** takes `config/<ref>.xml`, spelled as the disk spells it, a file made after the start included. One that does not load (parse, content version, a `<node ref>` as the root, a cooked `.bin` above it) is `not_editable` with the reason and no document is kept; a file that does not parse cannot say its root, so this kind answers it. A document stays open, with its edits, until the program ends.
- **The address** is that of the scene kind below the file's node: `node` is a path below it and, left out, that node itself; an id is `invalid_params`. A snapshot with no address is the file's node.
- **A write** is one step of the document's own history, which `undo` with the document's id takes back. It takes a new name. No component hook runs beyond what a load and a write of `enabled` run.
- **Put and the lists.** With `component` (and `index`) `doc_put` of a leaf is a `doc_set`; of an object or a list it replaces one whole top-level field of the component (`color`, `elements`, `sinks`) by JSON read strictly into a new component of the class (an unknown key, a wrong type or a `range` is `invalid_params`, a `readonly` or `hidden` value that the put would change is `read_only` / `hidden`); a path below that field, `type` and `enabled` are `type_mismatch`; an equal value is `changed: false` and no step. `doc_list_insert` / `doc_list_remove` edit a list field of the component as the scene's `scene_list_*` do (`type` of a factory list, `value` the element as a file holds it; a list of plain objects takes no `value`, `doc_put` of the list reaches the rest; `component_exists` for a UI component twice on an element). A change of a canvas's `elements` writes that list of the file whole, so the comments inside it go; any other field is patched in place.
- **The node's own lists.** Without `component`, `doc_list_insert` / `doc_list_remove` take `path` `components` or `children` of the file's node (`node` a path below it). `at` counts the entries of the form's list (an instance is one entry; past the end is the end for an insert, `out_of_range` otherwise). `components`: the class is `type` or `value.type` (`unknown_type`, `component_exists`), `value` gives its fields, a remove takes the entry at `at` out by its class. `children`: `value` is `{name, layer?, type?, components?}` (the `name` is required and checked as `scene_add_node` checks it; `children` inside it are `invalid_params`: add the grandchild with a further call); a remove takes the entry at `at` out, inline or `<node ref>`, by its `name`; an entry with no `name` is `not_editable`. Both go through `ChangeForm`: the refusals "below a `<node ref>`" and "would not load as written" stay. `doc_put` without `component` takes `layer` alone (a leaf); any other path is `not_editable`, and a whole node entry is put by `scene_put` of the scene, not here. A list edit or a put whose form a second load gives otherwise (an element the load drops) is `invalid_params`.
- **Nested instances** (a `<node ref>` below the file's node) are read expanded: a path goes into them and a snapshot shows their nodes with `sourceRef`. A write below one is kept and saved as an override of that `<node ref>`; one that no override can say, such as to the second of two children of one name (`Scene/Overrides/CLAUDE.md`), is `read_only`: edit its node file. A reference that cannot be used is not in the document and stays in the file.
- **A change of the file**, or of a node file it nests, on disk is taken in at the next operation: the unsaved fields stay over it, the steps are dropped. While the file is gone or does not load, or while edits wait and a nested reference cannot be used that could at the last read, every operation is `not_editable` and the edits wait.
- **The asset window of a node file** edits this same document (`src/Widgets/AssetInspector/CLAUDE.md`, "The node file window"): a `doc_set` shows in it at once and its Save, `edit.undo` and `edit.redo` are the document's, as the `undo` method is. A window writes several leaves of one gesture as one step (`NodeFileDocument::SetMany`, in process only: `doc_set` stays one leaf).
- **`editor_state`** has a row for a document with unsaved edits; the Scene Editor's pending rects of the same file are the same row.
- **`doc_save`** writes the document's edits alone and keeps comments, layout and `contentVersion`; with nothing unsaved it writes nothing. The pending rects are the scene save's: each writer keeps what the other changed elsewhere (the Scene Editor writes the whole rect of an element it edited). While the scenes are edited their instances take the written file in by the next frame (`src/Modules/BECore/Edit/CLAUDE.md`, "A changed node file"), and a `scene_save` ahead of that writes no old value as an override. `notes` say when the node had to be rewritten whole, and, while the scenes are not edited, when the instances the active scene holds get the file: at the Stop of a Play that the editor shows, else at the next load of the scene (a build without the editor does not keep what the scenes were made from, so a scene save before that may write the old values as overrides).

## Configs (kind `config`)

`ConfigDocumentSource` (`src/Widgets/ConfigEditor/`, editor code), registered by the Config Editor's model over the sessions the panel edits (`src/Widgets/ConfigEditor/CLAUDE.md`, "Sessions"). Without that panel's model there is no source: `doc_list` holds the panels' rows only.

- **Files:** every loaded XML config that is no content file (`IsContentRoot`), no `.bin` and not `TextureLibrary` (the sprite library's document); the id is `config:<stem>`. The stems `TextConfig` and `UIStrings` and `project.xml` are listed by `XmlShapeDocumentSource`, which the Config Editor's source leaves to it.
- **What opens.** A config opens as reflected objects when a type mirrors it: `CookableConfig<T>` (an app's cooked config) or `EditableConfig<T>` (`BECore/Cook/CLAUDE.md`, "Editable configs"; a document is found by root element for `BindingsDocument`), whose users are the window config (`SDLWindowFile`, stem `SDLWindowConfig`, element `window`), the particle presets (`ParticlePresetsFile`, stems `ParticlePresets` and `AppParticlePresets`, list `presets` of `preset`) and the bindings (`BindingsDocument`, lists `bindings` of `binding` and `machines` of `machine`; `context` and `formulas` are file-only: get `not_a_value`, put `invalid_params`). A `ConfigCheck<T>` of the root type runs at `doc_save` (a problem is `save_failed`, the file untouched) and in `content_validate`; the bindings' reads `Bindings 'the document': <where>: <what>`. A save of the particle presets reloads the Particle Editor's library. **Decision:** a reflected type, not a text write - the edits stay undoable steps, a save re-serializes the edited element whole (no layout promise for these files) and the check sees the same object the file reads into. A put takes a whole top-level field (`presets`), so `presets[1].effect` is `type_mismatch`: put the list or `doc_set` a leaf. `doc_open` makes no file (an app with no AppParticlePresets file has none).
- **`doc_open`** takes a config that opens as reflected objects. One edited as text is `not_editable` with the panel's reason; a content file (a scene, a node file) and the sprite library's file are none of this source's.
- **Open** lasts as long as the panel's model: a mode switch ends it, with the unsaved edits. A change of the file on disk keeps the document open and drops its edits. The config the panel merely shows is not open.
- **The address** is `path` alone, a property path (`ConfigDocumentAccess.h`): a path whose first name is a factory list of the root goes into an element (`sinks[0].minLevel`), any other into the root's object. `type` of an element is read only, `enabled` reads and writes a bool. A snapshot is the shape `JsonDeserializer` reads: root fields, and each list as an array of elements with `type`, `enabled` and fields.
- **Put and the lists.** `doc_put` of a leaf is a `doc_set`; of an object or a list it replaces one whole top-level field of the root's object or of an element (`music`, `sinks[2].filters`): a key left out is the default, the read is strict (an unknown key, a wrong type, a `range` is `invalid_params`) and a `readonly` or `hidden` value below the field that the put would change is `read_only` or `hidden`. A path below that field takes a leaf only (`type_mismatch`); a list or an element as a whole is `not_editable`. `doc_list_insert` / `doc_list_remove` of a list inside an object edit it as the scene's do (an element given as `value` replaces the list with it spliced in, so a type with a `readonly` or `hidden` field takes a default element only). On a **factory list** (`sinks`) `type` names the class (`unknown_type` for one the list does not take, among them a class whose destructor changes the program; `type_mismatch` when the list needs one and none is given) or `value` carries it in its own `type` (both may be given when they agree; `invalid_params` when they differ), with `enabled` and the fields (a key left out is the default); `at` is a position up to the size. The element is a step that undo and redo bring back whole; a Save writes its node at its place, or removes the node, and keeps every other node, comment and attribute.
- **Start settings:** `config:ApplicationConfig` stays writable, and the answers of `doc_set` and `doc_save` for it carry `warning` (`DocumentStartSettings.h`, the list of such configs is there): its fields (`headless`, `mode`, `renderer`, `fileWatch`) are read when the program starts, so the running editor does not change and a saved `mode` or `headless` changes the next start. No other document has the member.
- **Shared with the panel:** a write shows there, is one undo step of the config's history, and Ctrl+Z or a client's `undo` takes it back (the editor's Ctrl+Z reaches the scene's steps and the config's, no other document's). `doc_save` is the panel's Save (a failure also shows its toast); with nothing unsaved it writes nothing.

## Shaped XML documents (`TextConfig`, `UIStrings`, `project.xml`)

`XmlShapeDocumentSource` (`BECore/Widgets/XmlShapeDocumentSource.*`) makes three hand-read files documents of kind `config`: `config/TextConfig.xml` (`config:TextConfig`), `config/UIStrings.xml` (`config:UIStrings`) and the project's `project.xml` (`config:project`). Each is an `XmlShape` (`Widgets/XmlShape.h`: attributes with a kind and a range, lists of elements, a wrapper element) over `XmlFileDocument`'s normal forms, so undo, the patch-in-place of a save and the file's comments work as for a screen.

- **The address** is `path` alone: an attribute is a leaf (`default`, `pageSize`, `startScene`), a list is `name[i]` and goes into the element (`languages[0].strings[3].text`, `families[1].faces[0].weight`, `preload[2].to`). An attribute the file does not set is `not_found`; a text of `""` is a value, a missing one no translation. `doc_put` takes a leaf, an element or a list by JSON, `doc_list_insert` / `doc_list_remove` an element of a list.
- **The check** of the file (`XmlShapedConfigEntry::check`: a duplicate key or language id, a `default` that names no language, a face without a path, a weight or code point outside its range, an empty manifest name) runs at `doc_save` (`save_failed`, the file untouched) and in `content_validate`. A text is at most 16 KiB and a list 65536 elements (`XmlShapeLimits`), for client input only. A file with an attribute that does not parse as its kind is `not_editable` at the open; a missing or out of range one opens and is the check's.
- **The manifest:** `name`, `startScene` and `description` are editable, `engineVersion` and `contentVersion` read only (`read_only`). A save is followed by the stamp of the versions, so the document reads the file again at its next call and its undo history is dropped there. A save under `--content-overlay` is refused (the overlay covers `config/` and `assets/`, a write would reach the real project); `doc_open` of it needs an open project.
- **A save of `UIStrings` or `TextConfig`** changes the file, not the running app (read at the start; the answer's `notes` say so). An app with no `UIStrings.xml` has no strings document (`doc_open` makes no file). The String Table panel and the document are two editors of one file (`control-editor-api.md`, `editor_state`).
- **Decision:** a shape, not a reflected type: reflection has no wrapper-less list (every serializer, `XmlFieldDiff` and the generator would change) and a save keeps the file's own structure. An app's own file takes the registrar `XmlShapedConfig` in its executable.

## The sprite library (kind `library`)

`SpriteLibraryDocumentSource` (`src/Widgets/TextureEditor/`, editor code), registered by the Sprite Library's model, which a headless editor has too. Without that model there is no source.

- **One document,** `library:sprites`: the library in memory that the panel edits, with the `path` and `file` of the `TextureLibrary` config. It is open as long as the panel's model lives, with no `doc_open`, which only names it by that path. A mode switch ends it, with the client's steps and the unsaved mark; the library in memory keeps the values.
- **The address** is `path` alone: `sprites[i]` and a property of that sprite, `i` its position in the list (`SpriteLibraryDocumentAccess.h`). Another first name or an index outside the list is `not_found`; `sprites` and `sprites[i]` alone are `not_a_value`. A snapshot with no path is `{sprites}` as the file holds them; with one, the list, a sprite or a part of it.
- **Writes** follow the panel's rules. `name` renames in place (empty or taken: `out_of_range`). `atlas.name` puts the sprite into a group and `""` takes it out; it reads as `""` for a sprite with no atlas (a bad name: `out_of_range`). A packed sprite's `texturePath`, `srcRect` and `atlas` are `read_only` until it is unpacked, in the panel; `atlas.source` and `atlas.pack` are always `read_only`.
- **Put, add and remove.** `doc_put` takes `sprites[i]` (the whole sprite as `doc_get` shows it: what the value leaves out is the default), its `srcRect` (an object) or a leaf (the same as `doc_set`); the result is checked as the leaf writes are, so a packed sprite takes only a new `name`, `mipmaps` and `compress` and an `atlas` of `name` alone puts the sprite into a group (an unknown key or a wrong type: `invalid_params`; `atlas.source` and `atlas.pack`: `read_only`). The list `sprites` as a whole is `not_editable`. `doc_list_insert` of `sprites` (`at`, the end without it; `value` the sprite as a file holds it; no `type`) and `doc_list_remove` need an unused, non-empty `name` and a position within the list (`out_of_range`). A sprite is not added to a group's pack: Pack does that.
- **A write** (an add and a remove too) is one step of the history of the client's writes and joins no other; the value held already is none. The panel's selection stays on its sprite when one is added or removed before it. The panel does not list the steps and its Ctrl+Z does not reach them; `undo` with `library:sprites` takes them back. A change by the panel drops them. A step whose sprite was changed since is dropped when applied, so an undo overwrites nothing: an undo of an add takes the sprite out only while it is as the step left it, an undo of a remove puts it back at its place unless its name is taken.
- **`dirty`:** the panel changed the library since the last save, or the client's history is away from its saved point.
- **`doc_save`** is the panel's Save, of the changes of both; with nothing unsaved it writes nothing. It replaces `<sprites>` of the file with the library in memory: a change of the file on disk is not read into the library, so a save overwrites it. Sprites already on screen follow a write as they follow a panel edit.

## Screens (kind `uiDocument`)

`UIFileDocumentSource` (`BECore/UI/`, every build, registered by `CoreManager`); a document is a `UIFileDocument` (`src/Modules/BECore/UI/CLAUDE.md`, "Screen documents").

- **Files:** the `.ui.xml` files of the `assets` mount point and the open documents; the id is `uiDocument:<virtual path>`. A `.ui.html` is none of them (`unknown_document`): it is compiled and never written back.
- **`doc_open`** takes the virtual path of one, spelled as the disk spells it. A file that does not parse or loads with an error is `not_editable`, with the line, and no document is kept. A document stays open, with its edits, until the program ends.
- **The address** is `path` alone, a property path into the screen (`elements[0].children[1].style.x.value`, `elements[0].components[0].text`); an index counts what loads, so not an element that is switched off. A snapshot with no path is `{elements, variants}`, with one what it names; a value that is flat in a file (`style`, `box`) or that only a subclass or a component holds, past the element or component itself, is read leaf by leaf (`not_a_value`).
- **Not reachable:** variants and their overrides by path, an optional value the file leaves out (`style.minWidth`: `not_found`), and a theme token: a write of a channel of a token colour is `read_only` (edit the theme; the whole `color` can be written with another colour).
- **A write** is one step of the document's own history, which `undo` with the document's id takes back. It takes a new name. No canvas hook runs; a value is kept as a load of it gives.
- **Put and the lists.** `doc_put` of a leaf is a `doc_set`; any other value is spliced into the whole content as JSON at `path` and read strictly into a new `UIScreenContent`, so it reaches any depth (`elements[0].children[1].style`, an element whole, a list): an unknown key or a wrong type is `invalid_params` naming the place and nothing changes, an equal form is `changed: false` and no step. `variants` is `not_editable` and an empty path `invalid_path` (edit the file). An element holds one component of each class: an insert of a second is `component_exists`, a put whose load would drop a part is `invalid_params`, and neither leaves a step. `doc_list_insert` / `doc_list_remove` take a `path` that ends at a list (`elements`, `elements[0].children`, `elements[0].components`, a list inside an element): `type` a class of the factory (`UIElement` or a subclass, a UI component), `value` the element as the file holds it. A screen has no `readonly` or `hidden` field.
- **The save adds and takes out elements** (`PatchScreenForms` over `PatchListRuns` of `Widgets/XmlListPatch.h`, the algorithm the shaped documents use): the file's head and tail of a list stay as written, the middle is aligned by identity (the class and the name of an element, the class of a component), an element of one identity is patched in place with its comments, a class change is an element made anew, and an element that does not load (`enabled="false"`, a second component of a class) stays. A new element is written with every field the serializer gives, so it is longer than a hand-written one. A wrapper (`<children>`, `<components>`) is made at the first element and left when the list empties. The result has to load as the form (`save_failed` otherwise, never a whole rewrite); a component taken out of an element whose file holds its class twice is such a `save_failed`.
- **A change of the file** on disk is taken in at the next operation and drops the unsaved edits and the steps; the next `doc_save` notes it. While the file is gone or does not load, every operation is `not_editable` and the edits wait.
- **`editor_state`** has a row for a document with unsaved edits.
- **`doc_save`** changes the edited fields in the file and keeps the rest of it (`save_failed` rather than a rewrite when that does not load as the document); with nothing unsaved it writes nothing. While the files are watched, the canvases that show it are rebuilt at the call (`src/Modules/BECore/UI/CLAUDE.md`, "A changed screen file"). Without the watch the file leaves the resource cache, so a later load reads it, the canvases keep their elements and `notes` count those of the active scene whose `source` is the file.

## Materials (kind `material`)

`MaterialDocumentSource` (`BECore/Renderer/Material/`, every build, registered by `CoreManager`); a document is a `MaterialDocument` over the file, its edits are `MaterialEdits.h`. The file and its values: `src/Modules/BECore/Renderer/Material/CLAUDE.md`.

- **Files:** the `.material.xml` files of the `assets` and `config` mount points and the open documents; the id is `material:<virtual path>`. A material under `config/` is this kind's row alone, neither a `config` nor a `nodeFile`.
- **`doc_open`** takes the virtual path of one, spelled as the disk spells it. A file that does not read is `not_editable`, with the line, and no document is kept. A document stays open, with its edits, until the program ends.
- **The address** is `path` alone, by names, never by an index. The shader is the asset's, the engine's lit surface for an empty one. Values are those of the file (a colour is sRGB from 0 to 1).

| `path` | Value |
|--------|-------|
| `shader` | a shader of the library by name, `""` the lit surface; another name is `out_of_range` |
| `cull`, `blend` | the name of the enum value |
| `depthTest`, `depthWrite` | a boolean |
| `parameters.<name>` | a number, for a parameter of one component (more: `not_a_value`). `""` takes the item out, so the parameter has the shader's default again |
| `parameters.<name>.x` `.y` `.z` `.w`, or `.r` `.g` `.b` `.a` | a number, within the components of the parameter |
| `textures.<name>.texturePath`, `.spriteId` | a text, a new one too; an item left with neither is taken out |

- **Names** are the parameters and textures of the shader and those the file lists besides; any other is `not_found`, as is `shadowMap`, which is the renderer's. A parameter the file does not set reads as the shader's default, and a write of one component starts its item from it. With a shader that is missing or does not build, the names the file lists stay editable.
- **Snapshot:** with no path `{blend, cull, depthTest, depthWrite, parameters, shader, textures}` and `shaderError` when the shader has no interface. `parameters` and `textures` are objects by name over every name of the address: `{color, components, set, x, y, z, w}` (the components the parameter has) and `{set, spriteId, texturePath}`, `set` whether the file lists it, `unknown: true` for a name the shader does not have. With a path, what it names.
- **A write** is one step of the document's own history, which `undo` with the document's id takes back.
- **Put and no list.** `doc_put` takes `parameters.<name>` (a number, or an object of the components the parameter has: `x y z w` or `r g b a`), `textures.<name>` (`{texturePath?, spriteId?}`) or the whole `parameters` / `textures` object, and `null` takes an item out; a path that is a leaf (`shader`, `cull`, `parameters.tint.x`) takes its scalar as `doc_set` does. It is applied by the rules of `doc_set` to a copy of the asset, key by key, all or nothing (an unknown key or a name the shader lacks is the refusal of `doc_set`; a leaf with a value that is no scalar is `type_mismatch`). A put of an item names the components it sets and the rest go back to the shader's default (the item's own for a name only the file lists); a put of the whole object takes out the items it does not name; equal is `changed: false` and no step. A material has no list (items are named, their order is no part of what the file loads as): `doc_list_insert` and `doc_list_remove` are `not_editable` and say so.
- **Shows at once:** an open document holds the file's `MaterialResource` and gives it each form it takes (a write, an undo, a redo, a change of the file), so what draws the file shows the unsaved edits, and a component that loads the path later gets the same object. While the program watches its files, a change on disk reaches the resource with or without a document; a file that does not read leaves it as it was, and why is logged.
- **A change of the file** on disk is taken in at the next operation (at once while the files are watched): the unsaved fields and items stay over it, the steps are dropped. While the file is gone or does not read, every operation is `not_editable` and the edits wait.
- **`editor_state`** has a row for a document with unsaved edits.
- **`doc_save`** patches the edited fields and items into the file, the items by name, and keeps the rest of it with its comments and order (`save_failed` rather than a rewrite when that does not load as the document); with nothing unsaved it writes nothing.

## Which way each file is

The audit of the entry `editor-mcp-doc-writes`: each row was made a call on a headless `BagiDemo` (`BagiPlayer` with a project for `project.xml`) under `--content-overlay`, saved and read back. A **reflected** type is `CookableConfig<T>` or `EditableConfig<T>` (`Cook/CLAUDE.md`, "Editable configs"); a **shape** is `XmlShape`; a file with **none** answers `doc_open` with `not_editable` (a config edited as text) or `unknown_document` (no source lists it).

| File | Document id | Way | `doc_put`, `doc_list_insert`, `doc_list_remove` |
|------|-------------|-----|---------------------------------------------------|
| `ApplicationConfig`, `AssertHandlersConfig`, `AudioConfig`, `LoggerConfig`, `TestsConfig`, `AppsConfig`, `PlayWidgetsConfig` (scope `editor`) | `config:<stem>` | reflected, `CookableConfig<T>` | a whole top-level field; the root's lists where it has them (`sinks`, `handlers`, `tests`, `widgets`: `type` names the class) |
| `SDLWindowConfig` | `config:SDLWindowConfig` | reflected, `EditableConfig<SDLWindowFile>` | `window` (an object) or a leaf; no list (`not_a_list`) |
| `ParticlePresets`, `AppParticlePresets` (an app's own) | `config:<stem>` | reflected, `EditableConfig<ParticlePresetsFile>` | `presets` insert, remove, put |
| A bindings document (`DemoBindings`, `AppBindings`) | `config:<stem>` | reflected, `EditableConfig<BindingsDocument>` by root element | `bindings` and `machines`; the link check runs at `doc_save` (`save_failed` for a rule that calls with the wrong arguments) |
| A tutorial library (`DemoTutorial`) | `config:<stem>` | reflected, `CookableConfig<TutorialLibrary>` of the app | the lists of the library |
| `TextConfig`, `UIStrings`, `project.xml` | `config:TextConfig`, `config:UIStrings`, `config:project` | shape (`XmlShapeRegistry`) | an attribute, an element or a list; `engineVersion` and `contentVersion` are `read_only` |
| `TextureLibrary` | `library:sprites` | the sprite library's document | `sprites` insert, remove, put |
| `SceneConfig` | `scene:<name>` | the active scene | none: `scene_put`, `scene_list_insert`, `scene_list_remove` (`not_editable` names them) |
| A node file (`config/nodes/*.xml`) | `nodeFile:<ref>` | node file document | a field of a component, `components` and `children` of a node |
| A screen `.ui.xml` | `uiDocument:<path>` | screen document | anything but `variants`; `elements`, `children`, `components` |
| `.material.xml` | `material:<path>` | material document | `parameters.<name>`, `textures.<name>`, the two objects; no list (`not_editable` says so) |
| `UIConfig` | none (`not_editable`) | read by hand (`UISettings::FromConfig`); its four attributes are decimals and `XmlAttributeKind` has no float kind | none: a `Float` kind of `XmlAttributeKind`, or a reflected `UISettings`, would open it |
| `UIThemes` | none (`unknown_document`) | an app's file (the engine ships none) of colours by token; the Theme Editor writes it | none: a shape would need a colour kind |
| `EditorConfig`, `FieldHelpConfig`, `WidgetsConfig`, `config/panels/*.xml` | none (`not_editable`), scope `editor` | the editor's own, read by its panels and widgets; no content of an app | none |
| `*.bin` (cooked), `.ui.html`, `config/shaders/`, `imgui.ini` | none (`unknown_document`) | built or not content | none |

- An app's own `UIStrings.xml` and `AppParticlePresets.xml` are documents only when the file exists: `doc_open` makes no file.
- **`doc_list`:** `scope` is `all` by default; on `BagiDemo` 69 rows, 33 `app` and 36 `editor` (the panels' configs and `EditorConfig`, `FieldHelpConfig`, `PlayWidgetsConfig`, `WidgetsConfig`); `kind` and `scope` combine (`config` and `editor` is 36, `material` and `editor` none); any other `scope` word is `invalid_params`.
- A save of `SDLWindowConfig` or another reflected file writes the edited element again, without the comments and layout of the file (`Configs`); the shapes, screens, node files and materials keep them.
- `doc_list_insert` of a scene with a `value` that is no object is `invalid_params`, before the kind says `not_editable`; the answer without one names `scene_list_insert`.

## A new kind of document

A `ContentDocumentSource` (`BECore/Widgets/ContentDocuments.h`) registered with `CoreManager::GetContentDocuments().Add(...)`, its handle a member declared after it. Its ids are those of `editor_state` (`<kind>:<name>`, read back by `DocumentIdName` of `EditorDocumentRows.h`), so a row and its document are one; where no panel reports the unsaved documents, `CoreManager::GetEditorDocuments()` gets their rows too. `Open` answers null for a file that is not the source's, so the next one is asked, and an error for one it knows and refuses. Names and paths are client text: compare them, never intern them. `ContentDocument::Validate` is the kind's check for `content_validate` (`control-validate-api.md`): the document with its unsaved edits, no file written; a kind that does not override it is `unsupported_kind` there. A kind that takes more than a leaf overrides `Put`, `ListInsert` and `ListRemove` (each defaults to `not_editable`; a write there is one history step with the author left empty for `StampAuthor`). A kind that takes a path alone refuses the rest of a `ContentAddress` with `RequirePathAddress`; a snapshot of a part that is more than a leaf is `WriteSnapshotPart` (`ContentSnapshot.h`).
