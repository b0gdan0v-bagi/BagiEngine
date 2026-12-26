# Review follow-ups: a forgotten game press is released, and a cleanup of the editor widgets

- Version: 1.38.0
- Entry: engine-review-followups
- Merge: 7
- Date: 2026-12-24
- Bump: minor

## Added
- `FindTransformAbove()` in `Scene/NodeBox.h`, `NodeRefOfPath()` in `Scene/SceneNodeFiles.h`, `TryGetSceneNodePath()` in `Scene/SceneNodePath.h`, `IComponent::kEnabledFieldName` and `AsciiText::EndsWithIgnoreCase()`.

## Changed
- Editor: a press held in the game is released, without a click, when the game is paused, its picture is closed or a program attaches; before, the button stayed down.
- Editor: a popup closes when the part of the panel it belongs to is hidden.
- Editor: an engine workspace shows the panel of a document when it has nothing stored for it.
- Editor: the asset browser no longer lists `.blendsource.json` files.
