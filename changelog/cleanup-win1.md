# The editor draws a texture through one helper, and the scene editor's drags have a class of their own

- Version: 1.110.1
- Entry: cleanup-win1
- Date: 2026-12-29
- Bump: patch

## Changed
- The asset picker, the tiles of Files and the sprite library draw a texture through `DrawTextureInSquare`, and the panels make an `ImTextureID` through `ToImTextureId` (`AssetInspector/TexturePicture.h`, internal).
- `SceneDragRecorder` turns the drags of the viewport into steps of the history and `SceneSelectionAnnouncer` sends the selection events; both were parts of `SceneEditorWidget`.
