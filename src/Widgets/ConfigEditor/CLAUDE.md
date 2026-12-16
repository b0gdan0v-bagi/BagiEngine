# Config Editor

Edits any loaded XML config. The panel is an asset, `config/panels/ConfigEditorPanel.xml` (`<widget type="AssetPanelWidget" asset="ConfigEditorPanel"/>`: `asset` is the config stem, the asset's `id` is `ConfigEditor`), so the window is `Config Editor###ConfigEditor`. The format and the host: `src/Widgets/PanelAssets/CLAUDE.md`. Editor only (`BE_WITH_EDITOR`).

## The model and its commands

`ConfigEditorPanelModel` (an `IPanelModel`, source `editor`) is a view over the session of the selected config ("Sessions"). It owns the `ConfigDocumentStore` and its registration, the view of the selected session, the pending switch, the two popups, the `editor_state` document source (`EditorDocumentsHandle`) and the source of the `doc_*` methods ("The document source"). The asset binds only to its reflected view `ConfigEditorView` (flags such as `hasStaged`, `showTree`, `textMode`, `configMissing`, the two popup bools and their messages). The view is rebuilt when the selection, `ConfigManager::GetConfigCount()`, the unsaved flag, the session's open count or a notice changed and when the panel opens (a window may have saved while it was closed), never per frame; `Update` asks for the first two of the session's, because the drawers change the one while the slot is drawn and the store reopens a config on its own.

Commands are rows of the command table (`config.save` and `configEditor.select|reload|reloadDiscard|reloadCancel|switchDiscard|switchCancel`; the last six are not rebindable). Like every asset panel's commands they reach the model **only while the panel is open**, so `config.save` does not save the edits of a closed panel. While another editor of the configs claims the command (`ConfigDocumentStore::ClaimSave`) and is the undo target, the model leaves it alone: one chord saves what the person looks at. `view.configEditor` is the asset's `command`. A popup is open while its bool in the view is true; its buttons run a command that clears the bool.

`Initialize()` (the `IPanelModel` hook, once after registration) initializes the store, adds the two sources and registers the slot `configTree`; commands are not an event: `AssetPanelWidget::OnCommand` calls the model's `RunCommand` while the panel is open. Tests reach the model through `SelectConfig`, `SaveSelectedConfig`, `StageText`, `Undo`, `Redo`, `JumpTo`, `GetHistory`, `GetDocument`, `GetStagedChanges`, `GetStore`, `HasUnsavedEdits`, `DropStagedForChange`, `ShowsChangedOnDiskNotice`, `AppendDocuments`, `GetDocumentSource` and `UseConfigManager`.

## Sessions

The edit state of one config is a `ConfigDocumentSession`: the document or the staged texts with the note that says why, their history, the failed-write flag, the "changed on disk" flag, and Save, Reload and discard (`Reset`). It needs no ImGui. `ConfigDocumentStore` holds at most one per config name over one `ConfigManager`, so whoever edits a config shares its edits and steps.

- **Lifetime.** A session lives while it is selected, while it is held (`Hold`, for good: for a client; `HoldTyped` holds only a config that opens as objects), while a window shows it (`Show` / `Unshow`) or while it has unsaved edits. The selection leaving a clean one that nothing else wants drops it, so with the panel alone a switch clears the steps. Held and shown are two marks: held says a client has the document open.
- **Another editor** finds the panel's store in `ConfigDocumentStoreRegistry`, where the model keeps it for its lifetime. It keeps neither the store nor a session pointer between two frames; `Show` every frame marks a new store too. The window of a config asset is one (`Widgets/AssetInspector/CLAUDE.md`, "The config window").
- **Views.** `ConfigSessionView` (ImGui) is one view of a session, drawers and gesture; the panel's slot and every other editor have one each over the same session. It makes its labels again when the session's open count (unique over all sessions) or the version of its history moved by anything but its own draw, so a step, an undo or a change of type made anywhere shows in every view.
- **Changes under the editor.** The store listens to `ConfigChangedEvent` for every session, selected or not ("Unsaved edits"). Never keep a session pointer, or a handle into its document, across that event or a selection.

## Access by path

`ConfigDocumentAccess.h` reads and writes a session as a client of the control API names things (the addresses, leaves and codes are in the header; a client's write rules are `SetClientProperty`, `BECore/Control/ControlProperty.h`). It goes through the document, so a write shows in the panel and its Ctrl+Z takes it back: one write is one step, sealed on both sides. No ImGui, and no store: it works on whatever session it is given.

- **`PutConfigValue`** takes a leaf as a write; any other JSON replaces one whole top-level field of the root's object or of an element (`music`, a `Vector` field). It is read into a new object of the type (`ReflectedConfigDocument::MakeLike`), so a refused read, `range` and unknown keys included, changes nothing; `RequireWritable` of `scene_put` then compares the `readonly` and `hidden` values below the field, and only then `LoadField` swaps the text in and `NoteChange` records one step. A key left out is the default, as a file would have it. A path below the top-level field takes a leaf only, so a put of an element or of a factory list is `not_editable`.
- **`InsertConfigListElement`, `RemoveConfigListElement`** edit a list that lies inside an object (`PropertyAccess` serves them) and record the change of the field that holds it. An element given as data goes in as a put of the whole list with it spliced in, because `InsertLoadedListElement` takes only objects behind pointers, so a type with a `readonly` or `hidden` field takes a default element only.

## The document source

`ConfigDocumentSource` makes the configs documents of the control API's `doc_*` methods (what a client sees: `.claude/rules/control-document-api.md`). `content_validate` of one visits the objects the session holds (`ValidateConfigSession`, `.claude/rules/control-validate-api.md`). It edits through the sessions of the panel's store, so client and panel share one document, history and Save. The sprite library's file is left to the Sprite Library's document. An open document is a held session. `editor_state` lists the selected config and every other session with unsaved edits, whoever keeps it. A client's write or save changes what the view shows without moving anything `Update` compares (a save under a content overlay moves the file), so the source tells the model to rebuild it.

## Typed and text modes

A selected config opens as **reflected objects** when `ReflectedConfigDocument::Open` takes it, and as its **XML tree** otherwise, with a line saying why (`textModeNote`). Both are drawn in the slot `configTree`; the slot stays C++ because neither fits an asset without a language. The slot's controls keep their own `PushID`s; the ids of the control API are the chain of the asset's element ids followed by them. A frame without an edit allocates nothing of the panel's own.

- **How a config gets typed editing:** its stem has a `CookableConfig<T>` registration (`BECore/Cook/CLAUDE.md`, "Registering a config"; a game registers its own the same way). A cooker written by hand has no root object and stays text.
- **A content document** (`<root>/<type folder>/<id>`, `ContentRootRegistry::FindDocument`; `Cook/CLAUDE.md`, "Registering a content root") gets it from its root's registration, no `CookableConfig`: `Open` takes the element of the folder's type inside the root's part of the `<asset>` as the object (the `Vector<Struct>` fields of a type edit through the visitor), and Save patches that element alone, so the other parts and the comments stay as written. A document with no such object stays text with `no <sim> object`; a cooked `.bin` document is text mode with `a cooked file is read-only`. The panel model calls `LoadContentRoots` once at `Initialize`, which is how the documents get into the list.
- **No hooks on load.** The objects are made and deserialized, never initialized: `Initialize` would start what the program already runs (a sink subscribes to the log, a `FileSink` truncates its file). The reflected load of a pointer does initialize, so the document makes the elements of the root's factory lists itself, and a pointer anywhere else makes text mode.
- **Constructors and destructors do run.** A type whose destructor changes the program is refused by name (`kTypesThatChangeTheProgram`). Nothing detects another one: a game's widget or element type whose constructor or destructor touches global state is made and destroyed by the editor like any other, so it must guard itself.
- **Read as the cook reads:** strict values; an unknown or missing `type` and a malformed value make text mode, an unknown key does not.
- **Save writes what changed** into the loaded DOM, object by object, against what each object serialized right after its load: comments, disabled elements, unknown attributes and fields left to their default stay as written; an edit undone is no edit. A changed `type` keeps the attributes the new type does not read. A type that cannot read the element is refused with a line in the panel. Elements are not added or removed.

`ReflectedConfigDrawer` draws the objects through `ImGuiPropertyVisitor` (`src/Widgets/SceneEditor/`): a field needs no editor code. `ConfigTreeDrawer` draws the XML node tree of a text config with a text field for every attribute and text; a value confirmed with Enter goes to `ConfigDocumentSession::StageText`, which stages it (a value equal to the file's is no staged edit). A field is filled with the staged or the file's value every frame, so it keeps no text of its own and what is left without Enter is dropped; it grows with the value (`Widgets/ImGuiTextInput.h`, for any editor field). It guesses no type from a value: a control other than text comes from a reflected type only. `ConfigFieldSchema` is a stub of deprecated no-ops.

## What the document records

A `ReflectedConfigDocument` given a `CommandHistory` (`SetHistory`; `src/Modules/BECore/Edit/CLAUDE.md`) records its edits as data (`ConfigEditCommands.h`: an object by list and element index, and its type), and `ApplyEdit` brings one command to either side.

- **Field edits** are what `NoteChange` finds changed since the last note. **The `enabled` box and a change of `type`** are steps that never merge; a refused type is none.
- **A change of type holds both sides whole** (type, `enabled`, every field). A side is applied by reading the element from the DOM as it is now and loading the held fields over it, because a Save may have changed that element: what the next Save writes is measured against the new read. When the element cannot be read as that type any more, the step fails and is dropped.
- **Fields load under the document's link scope**, so a `from` finds the `<context>` of the file (the DOM's, not an unsaved edit of it).
- **Not recorded:** state outside reflected fields. An edit of it only marks the config unsaved, and an undo of a change of type does not bring it back.

## Undo and redo

Every session has one `CommandHistory`, for its life: a reset clears it and never replaces it, because the History panel keys on the document name and the history's version. A client's `undo` / `redo` / `history` with a config's `document` id move this history too (`ConfigContentDocument::JumpTo`), so they and Ctrl+Z take back the same step. The scene's history is another and never takes a config's step. With nothing selected the model answers an empty one.

- **Steps.** In typed mode those of the document (above). In text mode each confirmed value is one, with the text the field showed before and the one after; it never merges, and the value shown already is none. Applying it stages the same way.
- **The model is an undo target** (`Widgets/EditorLayout/CLAUDE.md`, "Undo targets"): `edit.undo` and `edit.redo` reach this history only while it is the target, in remote mode too, since the configs are local.
- **A gesture is one step:** a view asks `EditGesture` before it draws and seals the open step. One that was not drawn the frame before starts afresh, or it would end a gesture it saw nothing of.
- **After an undo, a redo or a jump** the view of the panel is rebuilt.
- **A Save keeps the steps** and marks the saved point, so a later gesture does not join the saved step. A typed document is not opened again: `Apply` left it consistent with the XML. A text config is read again, and when it now opens as objects the steps go, as no object takes a step of texts.
- **Cleared** by a reload, a discard and a change of the config under the editor, and gone with a dropped session: the commands fit one document in one mode.
- **The unsaved mark is by content**, not by the saved point: an undo back to the saved values is clean because nothing differs, in text mode as in typed.

## Unsaved edits

Edits stay in memory until Save, and go with the store when the editor is left (a warning per config). Both kinds hold node handles into the config's document, so a `ConfigChangedEvent` drops the edits of that config's session and opens it again (`DropForChange`); a session that is neither selected, held nor shown goes instead. A selected or shown one that lost edits gets the "changed on disk" notice, which the selection leaving a shown one does not clear; one that is not selected logs a warning. A session's own Save and Reload ignore the event they cause. Reload and switching configs ask first when there are unsaved edits, and "discard" discards the selected session's; a switch away from a config a window shows asks nothing, since its edits stay in sight. A save that cannot write the file leaves the edits in the loaded XML, so the config then stays unsaved, whatever is undone or redone, until a save succeeds.

## Tests (only with `BE_WITH_EDITOR`)

`ReflectedConfigDocumentTest` covers the document over copies of shipped configs. `ConfigEditorSaveTest` tests the save path without ImGui: the edit goes through the document and `Apply` on a copy, `XmlDocument::SaveToFile` writes a temporary file, and the file is loaded back into the real consumer; never test it through `ConfigManager::SaveConfig` on a shipped config, that overwrites the file in the repository. `ConfigDocumentStoreTest` covers the sessions' lifetime, `ConfigDocumentAccessTest` the access by path, `ConfigDocumentControlTest` the `doc_*` methods over a real model, `ConfigEditorPanelModelTest` the model, `ConfigEditorUndoTest` its undo and redo and two views of one session, and `ConfigEditorAssetTest` draws the shipped asset through a real `AssetPanelWidget` over `ConfigEditorTestModel` (the model on a test's own `ConfigManager`).

## The window id

The window is `Config Editor###ConfigEditor`: ImGui keys `imgui.ini` and named layouts by the `###` id, and the ready layouts of the workspaces dock the window by it. An ini or layout saved before the asset named the window `Config Editor`; `MigrateLegacyWindowNames` renames that section on load.
