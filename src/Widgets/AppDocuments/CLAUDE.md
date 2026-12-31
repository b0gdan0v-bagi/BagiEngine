# App documents

A document of an app (a map, a level) that the engine's editor opens, saves and undoes. Editor only. It is not an app's `AppEditorTools` (`.claude/rules/apps-editor-tools.md`): a document is edited while no app is active.

## What an app implements

A class that derives `IAppDocument` (`IAppDocument.h`) with `BE_CLASS`; `AppDocuments::Discover` makes one of each. The module that declares it links `RuntimeModule`, and the class and everything it needs from the editor sit under `#if BE_WITH_EDITOR`. The example: BagiDemo's map (`tools/demo/CLAUDE.md`, "The map document").

- **Kind** (`GetKind`): `[a-z][a-z0-9_]*`, unique, not the prefix of an engine command (`edit`, `scene`, `view`, ...), else the document is refused with one error line.
- **One history per document.** Every change is a step of its `CommandHistory`; `JumpTo` applies the commands and answers `NothingToDo` while `TakesSteps()` is false. Ask `TakesSteps()` before any edit of your own.
- **`New` and `Open`** replace what is open and start an empty history; a failure changes nothing, unsaved changes included. `Save` marks the saved point (`CommandHistory::MarkSaved`), which is what `IsDirty()` reads by default.
- **`GetDocumentName`** is empty with nothing open. `GetDocumentPath` is the virtual path a save writes: `editor_state` names it and the real file (`FileSystem::WriteTarget`).
- **`GetDocumentFiles`** is every file `Save` writes, by default `GetDocumentPath` alone. A document of several files overrides it, or a change of the others is written over unasked.

## Commands and panels

`DeclareCommands` is asked once: each `AppDocumentCommand` becomes `<kind>.<name>` (`[a-z][a-zA-Z0-9_]*`), a palette row, an `editor_command` of an agent and a name a panel asset's button may use. The kind gets `<kind>.new` and `<kind>.open` besides, which open the dialog at that kind. A declared command runs only while a document of the kind is open, and its sentence of refusal is shown like the dialog's; one with a meaning for its argument takes a text, which is empty from the palette. An app's `AppEditorTools` command of the same name is neither listed nor run.

A command whose work takes many frames names its `IControlJobKind` in `AppDocumentCommand::job` (the contract: the comment there), and an agent then follows the run as a job (`.claude/rules/control-jobs-api.md`).

`GetPanelAssets` names panel assets (the app's `config/panels/`, `src/Widgets/PanelAssets/CLAUDE.md`), hosted by `AppDocumentPanelsWidget`:

- They open with the document and are gone when it closes; no `WidgetsConfig.xml` line names them. `document.showPanels` opens again what the person closed (in a column only where no panel of the document stands, the first of several), so the asset's own `command` stays empty or an editor row. A `Docked` or `Floating` one that a workspace of the app names by its `id` (`src/Widgets/EditorLayout/CLAUDE.md`, "Workspaces of an app") opens where the person or a workspace put it and as the person left it (else as the last workspace applied says), so the person's close outlives the document; nothing keeps the open flag of any other (`IEditorPanel::IsKeptByWorkspaces`). In the Phone layout each docked one is a page.
- The focus arriving at one makes the document the undo target: a panel model needs no `OnFocusGained` for it.
- A document with a viewport tool opens on the Phone layout's Viewport page: its docked panels are pages reached from the bar, and its floating ones, which would cover the Viewport, start closed until `document.showPanels`. Prefer `window="Docked"` for such a document.
- The widgets are made and destroyed only at the start of the host's `Update`, so a model may see a frame with its document just closed: it reads `AppDocuments` each time and copes with no document.

## The viewport tool

`IAppDocument::GetViewportTool()` hands out an `IAppDocumentTool` (`IAppDocumentTool.h`), null by default, which lives as long as its document. It gets the pointer of the editor's Viewport in target pixels and in scene units, a mouse and one finger alike, and draws over the scene inside the viewport's pass.

**When it is in force:** its document is open and the Viewport's input mode in effect is `Edit`; not in the `Play` mode, where the app gets the pointer and the tool draws nothing, nor with a program attached. The Viewport is then the document's: no gizmo, rubber band, edit click, selection outline or content drop; `F` resets the camera; middle drag, Space+drag and two fingers stay the camera's, and so does the wheel unless the tool takes a turn (`OnWheel`: offered over the image with no camera pan going; the default takes none); the window's focus and each press make the document the undo target; a badge closes it. `Esc` cancels a press.

- A press holds its button to `Release` or `Cancel`, wherever the pointer goes; `Hover` and `Leave` are a mouse's. A second finger cancels, and two pinch the camera. A finger only presses `Left`.
- **A `Cancel` or a `Release` may arrive after `New`, `Open` or `Close` replaced the document.** The document drops its own stroke there; the tool must cope with having none.
- `NeedsFrames()` matters only while the editor sleeps between inputs; today it runs every frame.

## The registry

`AppDocuments` is a singleton that outlives the widgets, so a mode switch keeps the open document, its history and its row; it closes and releases them at `ApplicationCleanUpEvent`.

- **One document is open in the editor**, of any kind: opening one closes the other, once the new one has opened.
- **Unsaved changes are never dropped silently.** `RequestNew`, `RequestOpen` and `RequestClose` over a dirty document only wait (`HasQuestion`) for `AnswerSave`, `AnswerDiscard` or `AnswerCancel`; a failed Save keeps the question. An open of a name `ListNames()` lacks is refused instead of asked about.
- **A failed open is counted** (`GetOpenFailureCount`, `GetOpenFailure`): `editor_command` only emits `document.open`, and this is how it answers `open_failed`.
- **A save does not overwrite a change made outside.** `Save` is refused when a file of the document is not what it was after the last New, Open or save: `document.reload` (drops the edits) or `document.saveOverDisk` answers it, from the popup of the dialog. Without a refusal neither drops edits or writes. Save All only leaves the row dirty.
- **Undo.** A successful New or Open makes the document the undo target (`EditorUndoRegistry`), Close gives it back, and `Step` acts only while it is the target (`src/Widgets/EditorLayout/CLAUDE.md`, "Undo targets").

## At the start

A product whose editor is for its documents names one in `EditorConfig.xml`, `startDocument="kind/name"`: a first start opens it, a later one the document open last (`StartDocument.h`), so the panels of a document are on screen at once. It happens once a run, before the first frame, also behind a hidden window; `AppDocuments::TakeStart` keeps a mode switch from doing it again.

## The dialog

`config/panels/AppDocumentsPanel.xml` (a `Dialogs` host) over `AppDocumentsModel` runs the `document.*` rows (`EditorCommands.h`, `showPanels` apart), the commands of the kinds and `edit.undo` / `edit.redo` while the open document is the undo target. A request from anywhere else goes through `AppDocuments` too, and the model shows its question. A refusal is the sentence of the dialog that is up, else a toast.

The File menu and the Phone bar show the document items once a kind is registered, which the dialog's model does (`Discover`): an app with its own `config/WidgetsConfig.xml` lists `<widget type="AssetPanelWidget" asset="AppDocumentsPanel"/>` and, after `EditorLayoutWidget`, `<widget type="AppDocumentPanelsWidget"/>`, or has no documents or no panels of them.

With a program attached (`RemoteSessionRegistry::GetRemote()`) a document takes no step and no Save.
