# The engine says when 3D is not drawn, restarts a data-only app, and picks a 3D shape instead of its box

- Version: 1.9.0
- Entry: engine-silent-no-answers
- Date: 2026-12-23
- Bump: minor

## Added
- `status` answers `renderer` and `draws3D`; `play`, `screenshot` and `viewport_screenshot` answer a `note` while the active scene shows 3D that the renderer does not draw.
- The mesh shape `Sphere`: an ellipsoid of `size`, as round as `segments` says.
- `Ray3::EnterRoundedBox()` and `Ray3::EnterEllipsoid()`.
- `PlaySession::RestartRun()` and `PlaySession::IsRestarting()`: a running app starts over while the session stays in Play.

## Changed
- `reset` of a data-only app starts the run again on the scenes it began with; before it answered success and did nothing.
- A click on a rounded box or a sphere tests the drawn shape, not its box. Adapt: a click past a rounded corner now reaches what is behind; add a collider where the box was wanted.
- A save writes UI elements as the file has them and leaves the defaults out of new ones.
