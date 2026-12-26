# Editor MCP: script errors, script state and a stretch of keys

- Version: 1.24.0
- Entry: editor-mcp-game-gaps
- Date: 2026-12-24
- Bump: minor

## Added
- `input_play` plays keys, actions and frames in one call.
- `script_state` reads and sets the values of a running script.
- Every call that moves the game answers with the script errors it caused.
- `play` names the documents with unsaved edits that the game does not see.
- `scene_tree` answers the view size, `scene_add_node` takes a layer and components, and `scene_duplicate_node` makes a row or a grid.
- `describe_type` gives an example of a new object as `scene_put` takes it.

## Changed
- A refused write names every bad field and the form it wants.
- Experimental: `key_down`, `input_action` and the other input calls answer only what they touched. `input_state` gives the whole map.
- A second `remove()` of a node from a script does nothing.
