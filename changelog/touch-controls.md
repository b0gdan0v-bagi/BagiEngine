# UI: an on-screen stick and button for touch screens

- Version: 1.64.0
- Entry: touch-controls
- Date: 2026-12-26
- Bump: minor

## Added
- `UITouchStickComponent` feeds two axes and `UITouchButtonComponent` an action of `InputActions.xml` from a canvas, several fingers at once, so `input:axis` and `input:down` of a script work as with keys.
- `showOn="Touch"` of a canvas shows it on a touch device only: a phone, a browser with a touch screen, a system once a finger has touched, or a touch device picked in the Viewport.
- The guide has a recipe of touch controls for agents and a section with an example for people.
