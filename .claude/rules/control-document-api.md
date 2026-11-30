---
paths:
  - "src/Modules/BECore/Widgets/ContentDocuments*"
  - "src/Modules/BECore/Widgets/DocumentControl*"
  - "src/Modules/BECore/Widgets/ContentSnapshot*"
  - "src/Widgets/ConfigEditor/ConfigDocument*"
  - "src/Modules/BECore/Scene/SceneDocument*"
  - "tests/BECore/DocumentControlSceneTest.cpp"
  - "tests/BECore/DocumentControlTest.cpp"
  - "tests/BECore/ConfigDocument*"
  - "tests/Fuzz/MemoryDocuments.h"
---

# The `doc_*` methods: content files edited as documents

`RegisterDocumentControl` (`BECore/Widgets/DocumentControl.h`, registered by `CoreManager`). The module and its rules: `src/Modules/BECore/Control/CLAUDE.md`.

| Method | Params | Result |
|--------|--------|--------|
| `doc_list` | `{kind?}` | `{documents: [row]}` sorted by `id` |
| `doc_open` | `{path}` | the row |
| `doc_get` | `{document, path, node?, component?, index?}` | `{document, path, value}` |
| `doc_set` | `{document, path, value, node?, component?, index?}` | `{dirty, document, path, value}`, the value read back |
| `doc_snapshot` | `{document, path?, node?, component?, index?}` | `{document, value}`: the whole document, or what the address names |
| `doc_save` | `{document}` | `{document, file, notes, persistent}` |

A **row** is `{dirty, file, id, kind, name, open, path}`: a row of `editor_state` (`control-editor-api.md`) plus `open`, which says the methods that take a `document` reach it now.

- **`doc_list`** merges the rows of `editor_state` with the files of every source by `id`; where both have one, the panel's row stays. `kind` (a kind name of `editor_state`) keeps one kind.
- **Order of use.** `doc_open` takes the virtual path (the `path` of a row) and answers the `id` the other methods take as `document`. Opening an open document keeps its edits. There is no close: a source says how long a document stays open.
- **The address** inside a document is `path` and, for a kind with nodes, `node`, `component` and `index`, with the forms of the scene methods (`control-scene-api.md`, "Node ids"). Each kind says which it takes and answers the others with `invalid_params`; a wrong type, or `index` without `component`, is `invalid_params` for every kind.
- **Edits** stay in the document until `doc_save`. `file` is the real file a save writes (the copy under `--content-overlay`); `persistent` is false where saved files live only as long as the program (a web page). `notes` are the writer's lines about what it could not keep as it was.
- **Names.** The documents are authored, so a name field (`PoolString`) takes a new text too, up to `ReaderLimits::kMaxPoolStringBytes` bytes (the rule of `SetClientProperty`, shared with `scene_set`; `control-scene-api.md`, "Authoring mode").
- **Run mode.** Every method fails with `not_editor` outside the Editor mode: the documents are the editor's.
- `doc_list`, `doc_get` and `doc_snapshot` are quiet (`control-activity.md`).

## Codes

| Code | When |
|------|------|
| `not_editor` | The Game run mode |
| `invalid_params` | A param missing or of a wrong type; a `kind` that is none; a `value` that is no boolean, number or string; an address member the kind does not take |
| `unknown_document` | No source has the file, or no open document has the id |
| `unsupported_kind` | The path or id is of a document of a kind that no source edits (a content file, an `editor_state` row) |
| `not_editable` | The file is known and takes no edit this way; the message says why |
| `no_scene`, `node_not_found`, `component_not_found` | The scene kind, as in the scene methods (`control-scene-api.md`) |
| `save_failed` | The file was not written; the document stays unsaved |
| property codes | `get` and `set`: those of `set_property` (`src/Modules/BECore/Reflection/CLAUDE.md`, "Reflection methods"); `interning` for a new name over the limit |

## The scene (kind `scene`)

`SceneDocumentSource` (`BECore/Scene/`, every build, registered by `CoreManager` ahead of any panel's source).

- **One document, the active scene:** `scene:<name>`, with the `path` and `file` of `SceneConfig`; `dirty` is `IsDirty()` of the scene edit history. It is open while there is an active scene, with no `doc_open`, which only names it by that path (`no_scene` without a scene).
- **The address** (`SceneDocumentAccess.h`): `get` and `set` need `node`, a path or an id (`control-scene-api.md`, "Node ids"). With `component` (and `index`) `path` is a property of it, with the values, refusals and codes of `scene_get` / `scene_set`, `enabled` included. Without one, `path` is `layer` (an `int32`) or `name` (read only: a write is `read_only`).
- **Snapshot:** without an address `{name, nodes}`, the live tree with its generated nodes; a node; with `component` its fields; with `path` what it names (past lists and objects: `not_a_value`).
- **A write** is one step of the scene edit history and joins no other: an undo takes it back, with the unsaved mark. The value held already is no step; a change the history cannot capture marks the scene unsaved until a save. No `SceneNodeEditedEvent`: the Scene Editor would mark a change no undo clears. A generated node, or one below it, is written with no step and no mark. The editor's Locked and Hidden flags stop nothing. The touch is that of `scene_set` / `scene_set_node`.
- **`doc_save`** is the save of `scene_save` ("Saving" there), written also with nothing unsaved; the Scene Editor clears the unsaved mark on its event. Node files and the UI rects that wait for them are not written.

## Configs (kind `config`)

`ConfigDocumentSource` (`src/Widgets/ConfigEditor/`, editor code), registered by the Config Editor's model over the sessions the panel edits (`src/Widgets/ConfigEditor/CLAUDE.md`, "Sessions"). Without that panel's model there is no source: `doc_list` holds the panels' rows only.

- **Files:** every loaded XML config that is no content file (`IsContentRoot`) and no `.bin`; the id is `config:<stem>`.
- **`doc_open`** takes a config that opens as reflected objects. One edited as text is `not_editable` with the panel's reason; a content file (a scene, a node file) is `unsupported_kind`.
- **Open** lasts as long as the panel's model: a mode switch ends it, with the unsaved edits. A change of the file on disk keeps the document open and drops its edits. The config the panel merely shows is not open.
- **The address** is `path` alone, a property path (`ConfigDocumentAccess.h`): a path whose first name is a factory list of the root goes into an element (`sinks[0].minLevel`), any other into the root's object. `type` of an element is read only, `enabled` reads and writes a bool; no element is added or removed. A snapshot is the shape `JsonDeserializer` reads: root fields, and each list as an array of elements with `type`, `enabled` and fields.
- **Shared with the panel:** a write shows there, is one undo step of the config's history, and Ctrl+Z takes it back. `doc_save` is the panel's Save (a failure also shows its toast); with nothing unsaved it writes nothing.

## A new kind of document

A `ContentDocumentSource` (`BECore/Widgets/ContentDocuments.h`) registered with `CoreManager::GetContentDocuments().Add(...)`, its handle a member declared after it. Its ids are those of `editor_state` (`<kind>:<name>`), so a row and its document are one. `Open` answers null for a file that is not the source's, so the next one is asked, and an error for one it knows and refuses. Names and paths are client text: compare them, never intern them. A kind that takes a path alone refuses the rest of a `ContentAddress` with `RequirePathAddress`; a snapshot of a part that is more than a leaf is `WriteSnapshotPart` (`ContentSnapshot.h`).
