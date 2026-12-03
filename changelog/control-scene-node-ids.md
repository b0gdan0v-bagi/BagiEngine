# Control API: scene nodes are named by path only, which changes meaning after an edit

- Version: 0.31.24
- Entry: control-scene-node-ids
- Date: 2026-11-30
- Bump: patch

## Added
- The param `node` of `scene_tree`, `scene_get`, `scene_set` and `scene_set_node` takes a node id (a JSON integer, `SceneNode::GetRuntimeId()`) beside a path (a JSON string). An id names one node for as long as the scene stays loaded, through adds, removes, moves and renames, is never reused, is not saved, and a removed node's id answers `node_not_found` (`.claude/rules/control-scene-api.md`, "Node ids"). Adapt: nothing; a client that edits a scene in several steps may keep the id instead of the path.
- Every scene answer carries `id` beside `node`; `scene_tree` lists each node's `id`, `scene_pick` answers the picked node's `id` (0 on a miss). The MCP tools of `tools/control/bagi_mcp.py` pass and show the id. Adapt: nothing; a strict client that refuses unknown members accepts `id`.

## Changed
- The `node` of an answer to a request by id is the node's path now (for a request by path it stays the text of the request). Adapt: nothing for requests by path.
