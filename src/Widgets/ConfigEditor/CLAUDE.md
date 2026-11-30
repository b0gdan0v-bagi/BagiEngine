# Config Editor

Edits any loaded XML config. The panel is an asset, `config/panels/ConfigEditorPanel.xml` (`<widget type="AssetPanelWidget" asset="ConfigEditorPanel"/>`: `asset` is the config stem, the asset's `id` is `ConfigEditor`), so the window is `Config Editor###ConfigEditor`. The format and the host: `src/Widgets/PanelAssets/CLAUDE.md`. Editor only (`BE_WITH_EDITOR`).

## The model and its commands

`ConfigEditorPanelModel` (an `IPanelModel`, source `editor`) owns the selection, the pending switch, the open edits (a `ReflectedConfigDocument` or `StagedChanges`, "Typed and text modes") with their history ("Undo and redo"), the flags "changed on disk" / own write and the `editor_state` document source (`EditorDocumentsHandle`). `HasUnsavedEdits` is the one answer both modes give to Save, the popups and `editor_state`. The asset binds only to its reflected view `ConfigEditorView` (flags such as `hasStaged`, `showTree`, `textMode`, `configMissing`, the two popup bools and their messages). The view is rebuilt when the selection, `ConfigManager::GetConfigCount()`, the unsaved flag or a notice changed, never per frame; `Update` asks for the unsaved flag, because the drawers change it while the slot is drawn.

Commands are rows of the command table (`config.save` and `configEditor.select|reload|reloadDiscard|reloadCancel|switchDiscard|switchCancel`; the last six are not rebindable). Like every asset panel's commands they reach the model **only while the panel is open**, so `config.save` does not save the edits of a closed panel. `view.configEditor` is the asset's `command`. A popup is open while its bool in the view is true; its buttons run a command that clears the bool.

`Initialize()` (the `IPanelModel` hook, once after registration) subscribes to `ConfigChangedEvent` (commands are not an event: `AssetPanelWidget::OnCommand` calls the model's `RunCommand` while the panel is open), adds the `editor_state` source and registers the slot `configTree`. Tests reach the model through `SelectConfig`, `SaveSelectedConfig`, `StageText`, `Undo`, `Redo`, `JumpTo`, `GetHistory`, `GetDocument`, `GetStagedChanges`, `HasUnsavedEdits`, `DropStagedForChange`, `ShowsChangedOnDiskNotice`, `AppendDocuments` and `UseConfigManager`.

## Typed and text modes

A selected config opens as **reflected objects** when `ReflectedConfigDocument::Open` takes it, and as its **XML tree** otherwise, with a line saying why (`textModeNote`). Both are drawn in the slot `configTree`; the slot stays C++ because neither fits an asset without a language. The slot's controls keep their own `PushID`s; the ids of the control API are the chain of the asset's element ids followed by them. A frame without an edit allocates nothing of the panel's own.

- **How a config gets typed editing:** its stem has a `CookableConfig<T>` registration (`BECore/Cook/CLAUDE.md`, "Registering a config"; a game registers its own the same way). A cooker written by hand has no root object and stays text.
- **No hooks on load.** The objects are made and deserialized, never initialized: `Initialize` would start what the program already runs (a sink subscribes to the log, a `FileSink` truncates its file). The reflected load of a pointer does initialize, so the document makes the elements of the root's factory lists itself, and a pointer anywhere else makes text mode.
- **Constructors and destructors do run.** A type whose destructor changes the program is refused by name (`kTypesThatChangeTheProgram`). Nothing detects another one: a game's widget or element type whose constructor or destructor touches global state is made and destroyed by the editor like any other, so it must guard itself.
- **Read as the cook reads:** strict values; an unknown or missing `type` and a malformed value make text mode, an unknown key does not.
- **Save writes what changed** into the loaded DOM, object by object, against what each object serialized right after its load: comments, disabled elements, unknown attributes and fields left to their default stay as written; an edit undone is no edit. A changed `type` keeps the attributes the new type does not read. A type that cannot read the element is refused with a line in the panel. Elements are not added or removed.

`ReflectedConfigDrawer` draws the objects through `ImGuiPropertyVisitor` (`src/Widgets/SceneEditor/`): a field needs no editor code. `ConfigTreeDrawer` draws the XML node tree of a text config with a text field for every attribute and text; a value confirmed with Enter goes to `ConfigEditorPanelModel::StageText`, which stages it (a value equal to the file's is no staged edit). It guesses no type from a value: a control other than text comes from a reflected type only. `ConfigFieldSchema` is a stub of deprecated no-ops.

## What the document records

A `ReflectedConfigDocument` given a `CommandHistory` (`SetHistory`; `src/Modules/BECore/Edit/CLAUDE.md`) records its edits as data (`ConfigEditCommands.h`: an object by list and element index, and its type), and `ApplyEdit` brings one command to either side.

- **Field edits** are what `NoteChange` finds changed since the last note. **The `enabled` box and a change of `type`** are steps that never merge; a refused type is none.
- **A change of type holds both sides whole** (type, `enabled`, every field). A side is applied by reading the element from the DOM as it is now and loading the held fields over it, because a Save may have changed that element: what the next Save writes is measured against the new read. When the element cannot be read as that type any more, the step fails and is dropped.
- **Fields load under the document's link scope**, so a `from` finds the `<context>` of the file (the DOM's, not an unsaved edit of it).
- **Not recorded:** state outside reflected fields. An edit of it only marks the config unsaved, and an undo of a change of type does not bring it back.

## Undo and redo

The model has one `CommandHistory`, of the open config; the scene's history is another and never takes a config's step.

- **Steps.** In typed mode those of the document (above). In text mode each confirmed value is one, with the text the field showed before and the one after; it never merges, and the value shown already is none. Applying it stages the same way and makes the tree forget what the field holds.
- **The model is an undo target** (`Widgets/EditorLayout/CLAUDE.md`, "Undo targets"): `edit.undo` and `edit.redo` reach this history only while it is the target, in remote mode too, since the configs are local.
- **A gesture is one step:** the slot asks `EditGesture` before it draws and seals the open step.
- **After an undo, a redo or a jump** the labels of the objects are made again (a type may have changed) and the view is rebuilt.
- **A Save keeps the steps** and marks the saved point, so a later gesture does not join the saved step. A typed document is not opened again: `Apply` left it consistent with the XML. A text config is read again, and when it now opens as objects the steps go, as no object takes a step of texts.
- **Cleared** by a switch of config, a reload and a change of the config under the editor: the commands fit one document in one mode.
- **The unsaved mark is by content**, not by the saved point: an undo back to the saved values is clean because nothing differs, in text mode as in typed.

## Unsaved edits

Edits stay in memory until Save. Both kinds hold node handles into the config's document, so a `ConfigChangedEvent` for the **selected** config drops them, opens it again (`DropStagedForChange`) and shows "changed on disk"; the panel's own Save and Reload ignore the event they cause, and another config changes nothing. Reload and switching configs ask first when there are unsaved edits. A save that cannot write the file leaves the edits in the loaded XML, so the config then stays unsaved, whatever is undone or redone, until a save succeeds.

## Tests (only with `BE_WITH_EDITOR`)

`ReflectedConfigDocumentTest` covers the document over copies of shipped configs. `ConfigEditorSaveTest` tests the save path without ImGui: the edit goes through the document and `Apply` on a copy, `XmlDocument::SaveToFile` writes a temporary file, and the file is loaded back into the real consumer; never test it through `ConfigManager::SaveConfig` on a shipped config, that overwrites the file in the repository. `ConfigEditorPanelModelTest` covers the model, `ConfigEditorUndoTest` its undo and redo, and `ConfigEditorAssetTest` draws the shipped asset through a real `AssetPanelWidget` over `ConfigEditorTestModel` (the model on a test's own `ConfigManager`).

## The window id

The window is `Config Editor###ConfigEditor`: ImGui keys `imgui.ini` and named layouts by the `###` id, and the ready layouts of the workspaces dock the window by it. An ini or layout saved before the asset named the window `Config Editor`; `MigrateLegacyWindowNames` renames that section on load.
