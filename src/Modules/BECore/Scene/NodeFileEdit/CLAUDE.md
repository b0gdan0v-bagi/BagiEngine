# Node file from a node

A node of a scene becomes a node file (`config/<ref>.xml`, `../CLAUDE.md` "Node files") without losing anything on the way. No ImGui and no scene change here: the editor's rows and dialog are in `Widgets/SceneEditor`.

- **What may become a file** (`CheckNodeForFile`): not the root, a generated node or one below it, a locked node or one below it, nor an instance or a node at or below one. A copy of an instance would be a second source of its data, and a child added to an instance is saved as an override that a file of its own would lose: "Apply to prefab" is the way. The play session and the remote mode are the caller's to check.
- **The text** (`MakeNodeFileDocument`): the node is written inline with `AppendInlineNodeElement`, the instances below it stay `<node ref>` with their overrides. Refused when an instance's link cannot be kept, and **when the text does not load back as the node** (`LoadFileNode` and `HoldsSameData`): the proof is the contract, a refusal is better than a file that loses data. `contentVersion` is added after the proof, the loaders take it off before they read.
- **The reference** (`ValidateNewNodeFileRef`): `IsValidNodeRef` and no `.xml` or `.bin` of it in any layer of `config`; a file is never replaced. `WriteNodeFile` makes the folders and writes into the layer the editor writes to (`FileSystem::WriteTarget`: the content overlay or the project folder when one is set, else the top layer of `config`).

## The replacement (`ReplaceNodeByNodeFile`)

- **One step:** the file is written first, then one group of the history holds the new instance (made at the node's index, recorded) and the removal of the node: one Undo gives the node back with its children, one Redo the instance. A group a client has open refuses the call, because the step would join it. Needs `history` bound to the scene, as every edit.
- **The file stays after an Undo**: the history holds scene edits only, and a file an undo deleted would break a Redo or another scene that placed it. The instance must hold the node's data (`HoldsSameData`), else nothing was changed: the group is taken back and the file removed again.
- **A node file placed as a node** is `AddSceneNodeOfAsset` of kind `Node` (`Widgets/SceneEditor/SceneAssetDrop.h`), with `keepFilePosition` where no pointer says where.
