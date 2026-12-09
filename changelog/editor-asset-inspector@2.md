# Editor: a double click on an asset in the Asset Browser opens nothing: there is no inspector window per asset

- Version: 0.45.6
- Entry: editor-asset-inspector
- Merge: 2
- Date: 2026-12-09
- Bump: patch

## Added
- A node file (prefab) opens in its own inspector window, `nodeInspector`, over the shared `NodeFileDocument`: its tree, the components of the chosen node, one undo step per edit gesture, Save, the disk watched and the unsaved mark. Adapt: nothing; the editor build of a game gets it.
- `NodeFileDocument` gives a revision, a view, its history without a read, and a write of several leaves as one step. Adapt: nothing.
