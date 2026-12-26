# Input: a finger on the screen turns the camera

- Version: 1.69.0
- Entry: touch-look-area
- Date: 2026-12-26
- Bump: minor

## Added
- `UITouchLookComponent`: a look area on a canvas. A finger dragged over it feeds the mouse axes of the input map (`LookX`, `LookY`), so a script that turns the camera by the mouse needs no second path. It has a `sensitivity` (negative inverts), and a stick and buttons above it keep their own fingers.
- The touch controls recipe, the guide and its example show it; the Android export's warning about touch counts it.
