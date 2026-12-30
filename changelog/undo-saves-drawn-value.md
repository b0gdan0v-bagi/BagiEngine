# An undo no longer saves a value that only a draw wrote

- Version: 1.112.2
- Entry: undo-saves-drawn-value
- Date: 2026-12-30
- Bump: patch

## Changed
- An edit over a value that a draw has written keeps the authored value in its step: an undo followed by a save no longer writes the drawn value into the file. The same holds for one part of an element's `style`, for an aborted drag, and for an undo, a redo or a client's call under an open drag. Adapt: nothing to do.
