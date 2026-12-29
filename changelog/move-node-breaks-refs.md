# A scene put and a layout import that move nodes keep the references to them

- Version: 1.98.0
- Entry: move-node-breaks-refs
- Date: 2026-12-29
- Bump: minor

## Changed
- `scene_put` and `scene_import_layout` that move a node into or out of an instance write the references a move would break anew, in the same step, as `scene_move_node` and the hierarchy do. Before, such a reference named nothing afterwards, with no message.
- When such a reference cannot be written (its node is locked or generated, its text comes from a node file), the whole call is refused with `invalid_params`, which names the node and the field. A reference field the put itself writes keeps the client's text.
- `Scene::MoveNode()` still rewrites no reference, and its comment says so.
