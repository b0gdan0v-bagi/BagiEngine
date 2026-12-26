# Input: looking around with the mouse: mouse axes and a captured cursor

- Version: 1.58.0
- Entry: input-mouse-look
- Date: 2026-12-26
- Bump: minor

## Added
- An axis of `InputActions.xml` reads the movement of the mouse with `mouse="x"` or `mouse="y"` and a `sensitivity`. The engine's file has `LookX` and `LookY`.
- `input:captureCursor()` and `input:releaseCursor()` in scripts, `CoreManager::GetCursorCapture()` in C++, hide the cursor and hold it in the window. A pause and a loss of focus suspend it.
- In the editor a capture begins with a click on the Viewport, and Escape gives the cursor back.
- `mouse_move` lets an agent move the mouse of a running app; the answers of the input methods say whether the cursor is captured.
- The script guide has a recipe of a mouse look.
