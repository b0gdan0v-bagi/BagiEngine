# Undo of an apply, an undo under a drag and a changed node file lose no edit

- Version: 1.92.13
- Entry: tests-lost-work
- Date: 2026-12-29
- Bump: patch

## Added
- `SceneEditApplyingEvent` comes before `SceneEditHistory` undoes, redoes or rolls back steps. `SceneEditHistory::SuspendEdit()`, `RebaseEdit()` and `CancelEdit()` keep an edit that is open meanwhile, such as a drag, apart from those steps.
- Tests: every document the editor saves against a foreign write and a failed save, every gesture against what may interrupt it, every way out of the editor, and seeded sequences of edits, saves and undos over whole scenes. `BagiEditSequences` (label `extended`) walks many more seeds.

## Changed
- Undo of Apply to Prefab gives back what other instances of the file held, in every loaded scene; before, such an instance could lose an override of its own.
- Undo of an Apply to Prefab that wrote a node file and one nested in it takes back both. Before, it was refused or left one of the files as it was.
- A change of a node file marks a scene unsaved when the scene's file no longer says what the scene holds, for example when an instance kept its values. Before, the scene counted as saved.
- An undo by a control client during a drag in the viewport no longer passes the half-made value off as authored, and the drag goes on.
- A switch of the active scene during a drag or a typed value in the inspector takes that unfinished edit back, unless a save already holds it.
