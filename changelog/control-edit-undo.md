# Control API: edits cannot be undone or grouped (no undo, redo, history or edit transactions)

- Version: 0.45.1
- Entry: control-edit-undo
- Date: 2026-12-09
- Bump: patch

## Added
- Control methods `undo`, `redo` (by `steps`) and `history` (the steps with the name of the client that made each) over the scene's edit history; with `document` (an id of `doc_list`) the same over a config, a screen, a node file or the sprite library. Adapt: nothing; call them through `client.call` or `batch`.
- `edit_begin`, `edit_commit`, `edit_rollback`: a client's edit group of the scene, one undo step, rolled back whole or when its connection ends; while it is open, the writes of other clients that reach the scene are refused. Adapt: nothing.
- `ControlService::SetCallGate` and `SetClientEndHook`, `ControlClient::GetAuthorName`. Adapt: nothing.

## Changed
- `scene_set` and `scene_set_node` on an authored node are steps of the scene edit history (undoable, marking the scene unsaved); `SceneControlFieldWritten` is sent only for a write that is no step (a generated node or one below it). `RegisterSceneControl` and `RegisterSceneNodeControl` take an optional `SceneEditHistory*`. Adapt: a game that listened to `SceneControlFieldWritten` for every write also listens to the scene edit history.
