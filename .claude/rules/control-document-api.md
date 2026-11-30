---
paths:
  - "src/Modules/BECore/Widgets/ContentDocuments*"
  - "src/Modules/BECore/Widgets/DocumentControl*"
  - "src/Widgets/ConfigEditor/ConfigDocument*"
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
| `doc_get` | `{document, path}` | `{document, path, value}` |
| `doc_set` | `{document, path, value}` | `{dirty, document, path, value}`, the value read back |
| `doc_snapshot` | `{document, path?}` | `{document, value}`: the whole document, or what `path` names |
| `doc_save` | `{document}` | `{document, file, persistent}` |

A **row** is `{dirty, file, id, kind, name, open, path}`: a row of `editor_state` (`control-editor-api.md`) plus `open`, which says the methods that take a `document` reach it now.

- **`doc_list`** merges the rows of `editor_state` with the files of every source by `id`; where both have one, the panel's row stays. `kind` (a kind name of `editor_state`) keeps one kind.
- **Order of use.** `doc_open` takes the virtual path (the `path` of a row) and answers the `id` the other methods take as `document`. Opening an open document keeps its edits. There is no close: a source says how long a document stays open.
- **Edits** stay in the document until `doc_save`. `file` is the real file a save writes (the copy under `--content-overlay`); `persistent` is false where saved files live only as long as the program (a web page).
- **Run mode.** Every method fails with `not_editor` outside the Editor mode: the documents are the editor's.
- `doc_list`, `doc_get` and `doc_snapshot` are quiet (`control-activity.md`).

## Codes

| Code | When |
|------|------|
| `not_editor` | The Game run mode |
| `invalid_params` | A param missing or of a wrong type; a `kind` that is none; a `value` that is no boolean, number or string |
| `unknown_document` | No source has the file, or no open document has the id |
| `unsupported_kind` | The path or id is of a document of a kind that no source edits (a content file, an `editor_state` row) |
| `not_editable` | The file is known and takes no edit this way; the message says why |
| `save_failed` | The file was not written; the document stays unsaved |
| property codes | `get` and `set`: those of `set_property` (`src/Modules/BECore/Reflection/CLAUDE.md`, "Reflection methods"); a name field takes only a text the program knows (`interning`) |

## Configs (kind `config`)

`ConfigDocumentSource` (`src/Widgets/ConfigEditor/`, editor code), registered by the Config Editor's model over the sessions the panel edits (`src/Widgets/ConfigEditor/CLAUDE.md`, "Sessions"). Without that panel's model there is no source: `doc_list` holds the panels' rows only.

- **Files:** every loaded XML config that is no content file (`IsContentRoot`) and no `.bin`; the id is `config:<stem>`.
- **`doc_open`** takes a config that opens as reflected objects. One edited as text is `not_editable` with the panel's reason; a content file (a scene, a node file) is `unsupported_kind`.
- **Open** lasts as long as the panel's model: a mode switch ends it, with the unsaved edits. A change of the file on disk keeps the document open and drops its edits. The config the panel merely shows is not open.
- **The address** is a property path (`ConfigDocumentAccess.h`): a path whose first name is a factory list of the root goes into an element (`sinks[0].minLevel`), any other into the root's object. `type` of an element is read only, `enabled` reads and writes a bool; no element is added or removed. A snapshot is the shape `JsonDeserializer` reads: root fields, and each list as an array of elements with `type`, `enabled` and fields.
- **Shared with the panel:** a write shows there, is one undo step of the config's history, and Ctrl+Z takes it back. `doc_save` is the panel's Save (a failure also shows its toast); with nothing unsaved it writes nothing.

## A new kind of document

A `ContentDocumentSource` (`BECore/Widgets/ContentDocuments.h`) registered with `CoreManager::GetContentDocuments().Add(...)`, its handle a member declared after it. Its ids are those of `editor_state` (`<kind>:<name>`), so a row and its document are one. `Open` answers null for a file that is not the source's, so the next one is asked, and an error for one it knows and refuses. Names and paths are client text: compare them, never intern them. `ContentAddress` is what a method names inside a document; a kind that needs more than a property path adds to it.
