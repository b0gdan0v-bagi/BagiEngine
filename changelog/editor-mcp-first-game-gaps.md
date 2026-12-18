# Editor MCP: Play runs the open scene, clicks, scene delete, clearer refusals

- Version: 0.54.0
- Entry: editor-mcp-first-game-gaps
- Date: 2026-12-18
- Bump: minor

## Added
- `IGame::PlaysOpenScene()`: a game that returns true is played on the scene open in the editor.
- The editor's MCP server has the `ui_click` and `click_at` tools.
- `scene.delete` on the Scenes panel removes a scene from `SceneConfig.xml`, after a confirmation.

## Changed
- The `script_guide` index names UI element fields and paths; the hints of the refusals name the next step.
- A successful `scene_save` clears the unsaved mark when only inline nodes were edited.

## Breaking
- The editor's Play of a data-only game (the player) runs the open scene, not the start scene. Adapt: open the start scene with `scene.open` before `play` to play from the beginning.
- `ui_click` and `click_at` refuse with `no_active_game` while the scenes are edited. Adapt: call `play` before a click.
