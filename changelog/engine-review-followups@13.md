# Review follow-ups: editing, scripts, UI, textures and the GPU backends

- Version: 1.45.1
- Entry: engine-review-followups
- Merge: 13
- Date: 2026-12-25
- Bump: patch

## Changed
- Applying an instance to its prefab says which other instances kept their own values, and works when the undo history is full.
- SDL GPU copies the geometry of a frame once per buffer after its first set, so a frame of many small batches is submitted faster.
- Copying many nodes takes time in line with their number: ids are found without going over the whole scene each time.
- Experimental: scripts may hold at most 4096 UI variables. Adapt: raise `LuauLimits::variables` when an app needs more.
- Experimental: loading a state dump calls a script's `restore` after `start`, once every node stands, and nodes that `restore` spawns there are removed with a warning. Adapt: spawn in `start`, and assign `self.update` and `self.fixedUpdate` before `restore`.
- A script's bad or unread declarations are reported, also by `script_write`.
- A tree view disables and enables the rows it shows itself. An app that disables a single row does it through the row's `UIInputClicker`.
- An empty entry of a model scatter is reported.
- A texture that changes on disk while it still loads is read again.
- A device reset frees released textures first.
- A long seek of an animation no longer walks every loop it skips.
- 2D particles, 2D skeletons and groups with a screen layout below them stay in place when the world's origin shifts.
- A dragged element's box is right under a scroll view.
- A heat map redraws its edges when the camera moves the view.
