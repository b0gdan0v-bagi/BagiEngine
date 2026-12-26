# Input: an action map of keys, mouse and gamepad for scripts, C++ and the control API

- Version: 1.1.0
- Entry: input-actions
- Date: 2026-12-22
- Bump: minor

## Added
- The `InputActions` config (`config/InputActions.xml`, an app's or a project's own file replaces the engine's): a key, a mouse button, a gamepad button or a gamepad axis with a threshold sends a named action as the same `InputEvents::ActionEvent` a button of the UI sends; `<axes>` maps pairs of keys or buttons and gamepad axes to an axis from -1 to 1.
- `CoreManager::GetInputMap()` (`BECore/Input/InputMap.h`): the held actions and axes for C++ (`IsDown`, `GetAxis`).
- Scripts read the map through the global `input`: `input:down("Jump")`, `input:axis("MoveX")`; the script guide and the LuaLS stubs list it.
- Gamepads through SDL3, plugged in and out while the app runs.
- Control methods `key_down`, `key_up`, `input_action` and `input_state`, with their MCP tools, to test a mapping without a device.

## Changed
- The engine's default map sends `Jump` (Space, gamepad `a`) and has the axes `MoveX` and `MoveY` (arrows, WASD, the d-pad, the left stick). An app that wants other keys ships its own `config/InputActions.xml`.
- The focused Viewport of the editor gives its keys to the game while the scenes play and are not paused.
