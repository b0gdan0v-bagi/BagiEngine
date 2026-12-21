# An app brings its own document into the editor: undo, commands, panels and a Viewport tool

- Version: 0.65.3
- Entry: editor-game-documents
- Date: 2026-12-21
- Bump: patch

## Added
- `Widgets/AppDocuments/IAppDocument.h`: a class with `BE_CLASS` derived from `IAppDocument` is a kind of document the editor opens, saves, closes and undoes, with no app active. It is found by reflection; the contract is `src/Widgets/AppDocuments/CLAUDE.md`.
- `IAppDocument::DeclareCommands` adds commands named `<kind>.<name>` to the palette and to the buttons of panel assets, and `GetPanelAssets` names the panels that open and close with the document.
- `IAppDocumentTool` (`IAppDocument::GetViewportTool`): while the document is open the tool gets the Viewport's pointer, a mouse and one finger alike, and draws over the scene.
- The editor commands `document.*`: a Documents dialog, items in the File menu and the Phone bar, and the question about unsaved changes. Ctrl+S saves the focused document.
- The document kind `appDocument` in the control API's document list.
- BagiDemo has a map document, `demomap/pond`, painted in the Viewport.
