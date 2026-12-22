# Editor MCP: an agent types, hears, drags and clicks 3D nodes, and scene_put names what it removes

- Version: 1.4.0
- Entry: editor-mcp-exam-gaps
- Date: 2026-12-22
- Bump: minor

## Added
- The editor's MCP serves `ui_type`, `audio_state`, `scene_click`, `scene_pick` and `drag_at`.
- Control method `drag_at`: a press, moves with the button held and a release in one call.
- `scene_pick` takes `view: "viewport"` and picks over the editor's Viewport in either run mode.
- `scene_list_insert` takes a `value`, a whole canvas element or UI component as a snapshot shows it.
- `scene_set` takes a colour, a length and a corner radius as one value, and a flat style name of a canvas element (`elements[0].width`).
- `CheckParamNames` and `CheckCanvasTreeInsert`.
- Guide recipes for 3D, physics, play speed and `step`.

## Changed
- `scene_put` answers `removed` and `removedComponents`: the nodes and components the write took out.
- `scene_list_insert` refuses a parameter it does not take, where it was ignored before. Adapt: send only `node`, `component`, `index`, `path`, `at`, `type` and `value`.
- A scene control method that takes a component reads `index: null` as absent.
