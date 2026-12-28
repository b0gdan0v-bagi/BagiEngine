# UI, input, physics, animation: the other errors of the engine review

- Version: 1.87.3
- Entry: bugs-mac2
- Date: 2026-12-27
- Bump: patch

## Changed
- Physics 2D: a joint that is switched off and on again keeps the angle and the length it was made with, as in 3D, and pulls the bodies back to them. It used to take the pose of the moment it was switched on.
- Physics: `AddForce` and `AddTorque` are dropped while no enabled world component steps the scene, so they no longer add up into a launch; impulses still wait.
- UI: hiding a canvas or an element ends the press and the hold on it, and a release that never reaches the UI ends a drag. An RmlUi document on a hidden node takes no input, and a modal one keeps a Back from the screens under it.
- Control API: `ui_click` answers `not_clickable` for an element locked by a running transition, and an empty `action` and `value` for a press that only stopped a scroll.
- Clips: a `Particle` sub-track that one long step jumps over still plays its emitter for one update.
- A skeleton that stands still is not skinned again every frame, and a clip with many tracks is bound faster.
- A hidden or headless window is never full screen; in the editor on the SDL renderer an additive picture no longer changes how the same picture is drawn in a preview.
- Music: a new track started after the current one has ended no longer cuts off the one still fading out. A Back handler may add handlers.
