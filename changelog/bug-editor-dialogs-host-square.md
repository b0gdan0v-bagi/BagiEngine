# Editor: a black square covers the window's close button at launch (the host of a Dialogs panel asset becomes a desktop window)

- Version: 0.36.6
- Entry: bug-editor-dialogs-host-square
- Date: 2026-12-04
- Bump: patch

## Changed
- The invisible host window of a `Dialogs` panel asset stays in the main viewport, so no black square appears at the desktop's corner and its modals open over the main window. Adapt: nothing to do in a game.
