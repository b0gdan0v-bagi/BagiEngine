# A script's stop that edits the scene no longer crashes it

- Version: 1.92.2
- Entry: scene-lifetime-win
- Date: 2026-12-28
- Bump: patch

## Added
- `IDeserializer::NoteUnknownType()` and `GetUnknownTypes()`, `LogUnknownTypes()` (`SceneNodeInstance.h`).

## Changed
- A hook that runs while a node, a subtree or a scene is removed (`OnDetached()`, a script's `stop`) may no longer damage the scene: the removal survives an edit of the tree, and each component is told once.
- While a subtree is being removed, `InsertNode`, `InstantiateNode`, `CopyNode`, `DuplicateNode` and `MoveNode` refuse with one error in the log. Adapt: insert after the removal.
- A removed top-level node of a loaded scene is destroyed with its last holder; the scene kept it alive before. Adapt: hold an `IntrusivePtr`, not a raw pointer.
- `LoadNow()` of a streamed world, called while the world leaves the scene, makes nothing instead of reading freed pieces.
- An unknown component or node type in a scene or node file is one error in the log; it was replaced by an empty one without a word.
