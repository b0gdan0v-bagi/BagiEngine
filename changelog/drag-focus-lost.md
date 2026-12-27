# A drag in the viewport goes wrong on lost focus, a scene switch or Play

- Version: 1.85.6
- Entry: drag-focus-lost
- Date: 2026-12-27
- Bump: patch

## Added
- `ScenesWillCaptureEvent` (`BECore/Edit/PlayEvents.h`): sent by `PlaySession::Play()` before it captures the scenes, so that whoever holds a value that is not an edit yet gives it back.

## Changed
- A viewport drag of a node, a canvas element, a collider or a rope that loses the pointer (another window takes the focus) ends with the last valid value and no longer throws the node to about -3.4e38. A rubber band that loses the pointer selects nothing.
- A switch of the active scene during a drag gives the nodes of the scene left their start values back.
- A removal of the node through the edit history and a start of Play end a drag before they keep the scene, so neither undo nor Stop brings a half-dragged value back.
