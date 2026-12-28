# Undo around prefabs no longer loses edits

- Version: 1.89.8
- Entry: prefab-undo-loses-work
- Date: 2026-12-28
- Bump: patch

## Changed
- "Undo last apply" keeps what was done to an instance since the apply: such an instance keeps everything it has now, the applied values among it, as overrides of the old file. While an instance of the apply is deleted, the undo refuses until it is brought back.
- An apply to a prefab and its undo mark the scene as changed, so closing asks to save it.
- Undo no longer brings back a deleted node, component or canvas element with values of a node file that changed since: the steps are dropped, and the log says why. Saving a node file in the editor can drop them too.
- Values a draw wrote are no longer saved into the scene when a node file changes during a Play.
- Reverting one of two added canvas elements leaves the other one applicable, and a renamed child or canvas element of an instance can be applied.
