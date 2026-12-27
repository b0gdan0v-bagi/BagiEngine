# World streaming and scripts: a piece never stays half in, and a reload survives what a class does in it

- Version: 1.87.4
- Entry: scene-lifetime-mac
- Date: 2026-12-27
- Bump: patch

## Changed
- World streaming: a piece that is half way into the scene goes on when there is no focus, and is taken back when the component is disabled. It used to stay half in, hold the reference checks of the whole scene and keep removed nodes alive.
- World streaming: a piece that is still going in is kept from being drawn apart from its `visible` flag, so what its scripts write to `visible` stays. `SceneNode::IsDrawn()` says whether a node is drawn, `IsVisible()` only what the flag is.
- Scripts: a reload no longer crashes when the `__index` of a class removes the component or writes its `script` while the state is saved.
