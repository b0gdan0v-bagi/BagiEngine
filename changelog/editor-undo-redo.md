# Editor: no undo/redo for scene and config edits

- Version: 0.31.27
- Entry: editor-undo-redo
- Date: 2026-11-30
- Bump: patch

## Added
- Undo and redo of every edit in the Scene Editor and the Config Editor: Cmd+Z / Cmd+Shift+Z (Ctrl on Windows), the Edit menu and the History panel, which follow the focused editor. The scene history is `CoreManager::GetSceneEditHistory()` (`BECore/Edit/`: `CommandHistory`, `SceneEditHistory`, node and component snapshots). Adapt: nothing.
- `Scene::InsertNode(node, parent, index)` and an insert of an initialized component at an index put back what an undo of a removal restores; a restored node keeps its old runtime id. Adapt: nothing.

## Changed
- The generated `AcceptPropertyVisitor` of a reflected class returns a change of an inherited field too, so the unsaved mark and the history see an edit of a base class's field. Adapt: nothing; a game that counted on such an edit staying unseen gets it reported now.
