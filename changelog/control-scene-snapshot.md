# Control API: a part of a scene as exact JSON, and a changed copy of it put back

- Version: 0.33.5
- Entry: control-scene-snapshot
- Date: 2026-12-02
- Bump: patch

## Added
- `scene_snapshot {node?, depth?}`: a node or the whole scene as JSON, with the fields a save keeps. A snapshot over the size or nesting limit is refused (`snapshot_too_large`), never cut.
- `scene_put {node, snapshot}`: the differences of a changed snapshot as one undoable step: fields, nodes, components and canvas elements. A put with any refused part changes nothing.
- `IDeserializer::SetPoolNameMode` (`PoolNameMode`: `Intern`, `KnownOnly`, `SkipUnknown`) and `MakePoolName`: a JSON load that must not grow the PoolString table. `Intern`, the default, is the behaviour of before.
- `InsertLoadedListElement` (`Reflection/PropertyAccess.h`) and `SceneNode::AppendLoadedComponent`.

## Changed
- `SceneStructureEditedEvent` is also sent after a `scene_put` that wrote values alone.
- A component whose `Deserialize` makes a `PoolString` out of a text by hand should take it from `IDeserializer::MakePoolName`, else a `scene_put` can grow the table through it.
