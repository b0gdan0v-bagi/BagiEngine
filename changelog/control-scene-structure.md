# Control API: no structural scene edits (add, remove, move, rename nodes and components, list elements)

- Version: 0.31.28
- Entry: control-scene-structure
- Date: 2026-11-30
- Bump: patch

## Added
- Eight control methods change a scene's structure: `scene_add_node`, `scene_remove_node`, `scene_move_node`, `scene_rename_node`, `scene_add_component`, `scene_remove_component`, `scene_list_insert`, `scene_list_remove` (`.claude/rules/control-scene-api.md`). Each is one step of the editor's undo history, and the Scene Editor shows the change. The MCP tools of `tools/control/bagi_mcp.py` follow. Adapt: nothing.
- `SceneStructureEditedEvent` tells a listener that a node or component was added, removed, moved or renamed, or a list changed, by the control API or an undo; the Scene Editor listens to it. Adapt: a game panel that mirrors the scene tree listens to it beside `SceneNodeEditedEvent`.
- The property visitor can insert into a list (`ListAction::Insert`) and edit a list of pointers by type (`IPointerList`); `SceneEditHistory::AddNode` takes an index. Adapt: a `switch` over `ListAction` without a default handles `Insert`.
