# The scene editor refuses edits that a Save would drop

- Version: 1.89.19
- Entry: scene-root-component
- Date: 2026-12-28
- Bump: patch

## Changed
- The scene root takes no component while scenes are edited, as no scene file holds it: Add Component is off there and says why. `SceneEditHistory::AddComponent` and `InsertComponent` answer false for the root; during a Play it works as before.
- A node made at run time, such as a board's preview item, and what is below it are read-only in the hierarchy, the inspector, the viewport gizmos, the particle editor and "Use on selected" of Generate while scenes are edited. During a Play they are edited as before.
- A Save that leaves out nodes placed under a node made at run time shows a warning with their number.
