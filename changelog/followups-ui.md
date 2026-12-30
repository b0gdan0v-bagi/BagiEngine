# `@media` and state rules place an element by its edges, and a screen follows a written `source`

- Version: 1.114.0
- Entry: followups-ui
- Date: 2026-12-30
- Bump: minor

## Added
- An `@media` or state rule of an HTML screen may change what becomes `anchorMin`, `anchorMax`, `pivot` and `margin`: `left`, `top`, `right`, `bottom`, `inset` and the margins. Before, such a change was reported and left out.
- `asset_import` of a folder answers `skippedCount`, the number of files it left out.

## Changed
- A canvas whose `source` is written (the inspector, `scene_set`, an undo) shows the new screen at once.
- While an edit group is open `files_apply`, `asset_delete` and `doc_save` of a screen are refused with `edit_open` too. Adapt: commit or roll back the group first.
- A changed screen file drops the undo steps that address elements of a canvas no longer in the scene, so an undo cannot write into the wrong elements.
- A press whose release never arrived no longer holds the pointer, in a canvas and in an RmlUi document.
- The HTML compiler names a style sheet over the size limit once, and says that `left`, `top`, `right`, `bottom` and `inset` do nothing under a `display: flex` parent. Adapt: a screen that has them gets a new note in the log; remove them.
- `asset_import` of a folder lists at most 50 names in `skipped`. Adapt: read `skippedCount` for the number.
- An RmlUi document is left out of a shot without the screen UI, as a canvas is.
