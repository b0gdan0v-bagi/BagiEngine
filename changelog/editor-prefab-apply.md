# Editor: a prefab cannot be edited from its instance (no Apply to prefab, no Revert, no view of the overrides)

- Version: 0.45.9
- Entry: editor-prefab-apply
- Date: 2026-12-09
- Bump: patch

## Added
- Apply to prefab from an instance in the inspector: changed fields and the structural items (added or removed components, children and canvas elements) are written to the node file, and "Undo last apply" takes the last Apply back. Adapt: nothing; the editor build of a game gets it.
- `EditJournal` in `SceneEditHistory` (`GetJournal`, `ForgetEdit`, `JournalPause`): the keys of what was edited, following undo and redo; `NodeFileStructure` and `NodeFileWrites` in `BECore/Scene`. Adapt: nothing.

## Changed
- `PatchNodeFile` of a node file that still loads as the base now removes, moves and inserts what the shapes differ in, comments directly above an element going with it; the three-way patch stays for a file another writer changed. Adapt: nothing.
