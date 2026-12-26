# Scripts link to nodes, not to names

- Version: 1.32.0
- Entry: script-node-links
- Date: 2026-12-24
- Bump: minor

## Added
- A script declares fields of the types `node`, `nodes` and `choice`. A link is set on each node in the inspector or with `scene_set`, survives a rename and a copy, and a broken one is named by the component's `warning` and by `content_validate`.
- `node:parent()`, `node:children()` and `node:worldPosition(point)` for scripts.
- `ActionEvent::node` names the node that sent the action: the clicked node, or the canvas of a control.
- `TouchEvent` tells scripts and data the begin and the end of a touch of a 2D or 3D collider with `reportContacts` on, with the nodes of both sides.
- `NodeId`, a reflected field type that names a node an event may outlive.

## Changed
- Experimental: `scene_set` on a reference takes a node path or a node id besides the reference text, gives the target an id in the same undo step, and refuses a text that names nothing with `not_found`; it used to write it.
