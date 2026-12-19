# Review follow-ups (engine)

- Version: 0.58.0
- Entry: engine-review-followups
- Date: 2026-12-19
- Bump: minor

## Changed
- Control API: a client write that would not load back is refused (a `PoolString` with a control character, a component that cannot be disabled switched off); `scene_put` and `scene_set` keep components and the editor consistent; a client's structural edit no longer redirects the person's action in the editor. Adapt: nothing.
- Saves keep what was authored (sprite fields of a sprite from the library, node files written to the content overlay); editor failures and edits are no longer lost; `Path` appended to itself and a child inserted during attach are safe. Adapt: nothing.
- Renderer backends (SdlGpu, Vulkan, WebGL) recover after a reset and hold the buffers they bind; 3D contacts come in one order. Adapt: nothing.
- New `SceneEvents::SceneNodeRemovingEvent`, sent before `SceneEditHistory::RemoveNode()` takes a node out of the tree. Adapt: nothing.

## Breaking
- A node holds at most one `CharacterControllerComponent`: a second is refused (`PhysicsCharacterRefusal::SecondController`), and `CheckCharacter3D()` takes the controller as its first argument. Adapt: pass the controller to `CheckCharacter3D(controller, node, unitsPerMeter)`; content with two controllers on one node keeps the first.
- `UINodeFileSession::Save()` takes the `FileSystem` to write through. Adapt: pass the engine's `FileSystem` to `Save()`.
