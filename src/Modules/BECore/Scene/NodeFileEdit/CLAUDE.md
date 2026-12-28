# Node file from a node

A node of a scene becomes a node file (`config/<ref>.xml`, `../CLAUDE.md` "Node files") without losing anything on the way. No ImGui and no scene change here: the editor's rows and dialog are in `Widgets/SceneEditor`.

- **What may become a file** (`CheckNodeForFile`): not the root, a generated node or one below it, a locked node or one below it, nor an instance or a node at or below one. A copy of an instance would be a second source of its data, and a child added to an instance is saved as an override that a file of its own would lose: "Apply to prefab" is the way. The play session and the remote mode are the caller's to check. A reference that cannot follow the node ("The replacement") is refused by `ReplaceNodeByNodeFile` itself, not here.
- **The text** (`MakeNodeFileDocument`): the node is written inline with `AppendInlineNodeElement`, the instances below it stay `<node ref>` with their overrides. Refused when an instance's link cannot be kept, and **when the text does not load back as the node** (`LoadFileNode` and `HoldsSameData`): the proof is the contract, a refusal is better than a file that loses data. `contentVersion` is added after the proof, the loaders take it off before they read.
- **The reference** (`ValidateNewNodeFileRef`): `IsValidNodeRef` and no `.xml` or `.bin` of it in any layer of `config`; a file is never replaced. `WriteNodeFile` makes the folders and writes into the layer the editor writes to (`FileSystem::WriteTarget`: the content overlay or the project folder when one is set, else the top layer of `config`).

## The replacement (`ReplaceNodeByNodeFile`)

- **One step:** the file is written first, then one group of the history holds the new instance (made at the node's index, recorded) and the removal of the node: one Undo gives the node back with its children, one Redo the instance. A group a client has open refuses the call, because the step would join it. Needs `history` bound to the scene, as every edit.
- **References follow** (`NodeFileReferences.h`): the instance's ids are a scope of its own, so every reference held outside the node that names it or a node below it is written anew, in the same step, and the instance takes an `instanceId` only when one needs it. What is inside keeps its text. Refused before anything is written: a generated or locked holder, a field of a node itself (no history command writes one), a generated target, and a text that the node file of an instance around the holder holds, which is that file's to change and not the scene's (a text the scene wrote as an override is rewritten). Only what is in the tree is seen: not a node file that is not loaded, a canvas's `source` or an id a script spells.
- **The file stays after an Undo**: the history holds scene edits only, and a file an undo deleted would break a Redo or another scene that placed it. The instance must hold the node's data (`HoldsSameData`), else nothing was changed: the group is taken back and the file removed again.
- **A node file placed as a node** is `AddSceneNodeOfAsset` of kind `Node` (`Widgets/SceneEditor/SceneAssetDrop.h`), with `keepFilePosition` where no pointer says where.

## A move (`MoveNodeKeepingReferences`)

`scene_move_node` and the hierarchy's Move go through it, since a move into or out of an instance, or of an instance, changes the scope an id is looked up in. The other callers of `SceneEditHistory::MoveNode` rewrite nothing.

- **Asked of the moved tree:** every reference of the scene that resolves, those held inside the moved subtree too, is looked up again with the node at its new place; one that answers another node or none is written anew in the step of the move. The step joins an open group, which New Node File refuses.
- **Refused** as the replacement is (a generated or locked holder or target, a field of a node itself, a node file's text), and when no text reaches the target. All of it is decided ahead of the step, as `RollbackGroup` does nothing inside an open group.
- **Whose text it is** for a holder that moves with the node: only the node files of the instances it takes along. A plain node that leaves an instance is written by the scene from then on, so its texts are the scene's to change.
