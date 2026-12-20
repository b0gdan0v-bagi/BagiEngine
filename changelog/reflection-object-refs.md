# Reflection: a field cannot reference another object, so object graphs are not serialized

- Version: 0.59.4
- Entry: reflection-object-refs
- Date: 2026-12-20
- Bump: patch

## Added
- Reflected reference fields (`Reflection/ObjectRef.h`) to a node, a component or an asset, hard and soft. Nodes are
  named by `refId` and `instanceId`, which also work inside node-file instances and on copies.
- A hard reference that names nothing is logged at load; `content_validate` reports broken references and the schema
  names reference fields.
- The inspector shows a reference with a picker, and a pick is an undoable edit.

## Changed
- The layout of `SceneNode` changed: a game's cooked `.bin` files are cooked again after the update (its ordinary
  build or cook step).
