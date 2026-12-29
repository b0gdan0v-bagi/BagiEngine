# A scene save keeps the reference to a node file that did not load

- Version: 1.102.0
- Entry: scene-save-drops-unloaded-ref
- Date: 2026-12-29
- Bump: minor

## Changed
- A `<node ref>` whose node file is missing, does not parse or nests itself stays in the scene file as written, with its overrides, when the scene is saved. Before, the save removed it, and repairing the node file did not bring it back.
- The save is refused, with a reason that names the reference, where it cannot be kept: what holds it in the file is moved or removed, the scene would be written whole, or a reference inside a node file loads by now and the scene was built without it (load the scene again). `scene_save`, the editor and `doc_save` answer alike.
- `content_validate` reports a save that would be refused for this.
- A reference past `kMaxNodeNestingDepth` or `kMaxNestedNodeReferences` marks the scene as cut by a limit, so its save is refused too.
