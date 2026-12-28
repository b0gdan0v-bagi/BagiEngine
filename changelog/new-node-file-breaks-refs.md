# New Node File keeps the references to the node

- Version: 1.89.22
- Entry: new-node-file-breaks-refs
- Date: 2026-12-28
- Bump: patch

## Changed
- New Node File (`sceneEditor.newNodeFile` too) writes the references held elsewhere in the scene anew, so that they name the new instance or the node inside it. Before, they silently stopped resolving. One Undo takes them back with the rest.
- When such a reference cannot follow (its node is locked or generated, or another node file holds its text), nothing is replaced, no file is written, and the message names the node and the field.
