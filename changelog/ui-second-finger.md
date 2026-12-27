# UI: a second finger drives and breaks the press of the first

- Version: 1.85.5
- Entry: ui-second-finger
- Date: 2026-12-27
- Bump: patch

## Changed
- A press on a UI canvas belongs to the pointer that made it: a second finger no longer moves the slider the first one holds, no longer cancels its click, and its own drag of the game reaches the game. While an element is held, another pointer's press on an element of the same canvas is consumed and does nothing; that also holds for `ui_click` and `click_at`.
- `UICanvasInput::TakeButton(button)` and `ReleaseButton(button)` are deprecated: pass the pointer first, `TakeButton(event.which, button)`.
- Editor: a click in the viewport is no longer lost when the pointer moves in the frame of the release.
