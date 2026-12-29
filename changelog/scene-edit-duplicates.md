# The scene, the editor and the config code share one set of helpers

- Version: 1.108.0
- Entry: scene-edit-duplicates
- Date: 2026-12-29
- Bump: minor

## Added
- `CoreManager::FindActiveScene()`: the active scene, or null without a scene manager or a scene.
- `SceneNode::GetDepth()`, `CollectRuntimeIds()`, `AllowsSeveral(const ClassMeta&)`, `PivotInBox()`, `HasAlpha(Color)`, `UIElement::HoldsComponent()`, `PathFilenameAnySeparator()`.
- `NullPropertyVisitor` (`Reflection/NullPropertyVisitor.h`): the base of a property visitor that only reads.

## Changed
- `Scene.h` no longer includes `Reflection/TypedRef.h` and `Reflection/DataAccessor.h`.
- `scene_add_node` and `scene_move_node` take `null` for `index` and `layer` as left out.
- A config or sprite value that cannot be read is refused with the same text as a scene value; the error codes are unchanged.

## Migration
- A file that used `TypedRef` or `Ser::DataAccessor` through `Scene.h` includes `<BECore/Reflection/TypedRef.h>` or `<BECore/Reflection/DataAccessor.h>` itself.
