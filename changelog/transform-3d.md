# The scene transform is 2D and absolute: one 3D transform (position, quaternion, scale) relative to the parent, 2D moved onto it with a migration

- Version: 0.37.0
- Entry: transform-3d
- Date: 2026-12-04
- Bump: minor
- Content version: 7

## Added
- `TransformComponent` is a 3D transform relative to the nearest ancestor with a transform: a position, a quaternion and a scale, with 2D accessors (`GetPosition2D` / `SetPosition2D`, `GetRotationDegrees` / `SetRotationDegrees`, `GetScale2D` / `SetScale2D`) and the cached place in the scene (`GetWorldPlacement`, `GetWorld2D`, `GetWorldMatrix`).
- `RectComponent`: the size and the pivot of a node's box. `Scene/NodeBox.h` reads and writes the box (`FindNodeBox`, `GetNodeSize` / `SetNodeSize`, `GetNodePivot` / `SetNodePivot`, `AddNodeBox`).

## Changed
- A clickable or a pointer target on a turned or scaled node takes the pointer on the turned and scaled box.

## Breaking
- The public fields of `TransformComponent` (`_x`, `_y`, `_width`, `_height`, `_rotation`, `_pivotX`, `_pivotY`) are gone, with no deprecated alias. Adapt: position and turn go through the setters of `TransformComponent`, size and pivot through `NodeBox.h`; code that builds a node calls `AddNodeBox(node, rect)`.
- Positions are relative to the parent, so moving a node moves the nodes below it, also by an override on a `<node ref>`. Adapt: code that writes scene positions into a nested node writes them relative to its parent; code that moved the children by hand stops doing so.
- A node with a transform and no `RectComponent` has no size (it was 1 by 1). Adapt: give the node a `RectComponent`; the migration adds one in content.
- `PointerTargetComponent::GetNodeRect()` is gone. Adapt: use `FindNodeBox(node)`.
- `scene_get` and `scene_set` show the new fields: `x y z`, `rotation` as a quaternion, `scaleX scaleY scaleZ`, and size and pivot on `RectComponent`. Adapt: a tool or a script that reads or writes `width`, `height` or the pivot names `RectComponent`.

## Migration
- `python3 engine/tools/migrate/migrate.py <game folder>`: step `s0006_transform_3d` (6 to 7) moves size and pivot into a `RectComponent`, makes the positions of nested nodes relative and the rotation a quaternion. Read its notes: they name the nested nodes whose positions code may write. Inline scene XML in a game's tests is changed by hand.
