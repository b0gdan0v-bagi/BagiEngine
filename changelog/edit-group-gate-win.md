# An open edit group also holds the editor's commands

- Version: 1.92.5
- Entry: edit-group-gate-win
- Date: 2026-12-28
- Bump: patch

## Added
- `EditorCommand::sceneGroup` (`SceneGroupRule`): what an open edit group refuses of a command called by `editor_command`; `RefuseInOpenGroup()` (`SceneControlGroup.h`) asks the same for a control method of an app.
- `CommandHistory::Push()` returns the step it did not keep.

## Changed
- `editor_command` answers `edit_open` while an edit group is open for a command that saves, undoes, or takes in or removes a content file (`scene.save`, `file.saveAll`, `config.save`, `edit.undo`, `fileChanges.apply`, ...), and to every client but the group's owner for one that writes the scene or changes which scene is open. Buttons, menus and hotkeys of the person are not refused. Adapt: commit or roll the group back first; a command of an app that saves or writes the scene sets `sceneGroup` on its row.
- An edit that changes nothing leaves no mark in the edit journal, so a later apply or merge does not take the field for an edited one.
- An edit of a scene card is no longer joined with one from before a change of the list.
- `terrain_edit`, `terrain_paint` and `model_make_lods` count as file changes of the agent: the Files panel's list and the activity record show them.
