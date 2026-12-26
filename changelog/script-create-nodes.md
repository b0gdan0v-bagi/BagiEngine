# Scripts create and remove scene nodes

- Version: 1.13.0
- Entry: script-create-nodes
- Date: 2026-12-23
- Bump: minor

## Added
- `self:spawn(file, parent, name?)` and `self:clone(source, parent, name?)`: a script makes a node from a node file or a copy of a node of the scene. Such a node is never saved; the number per scene and per frame is limited.
- `self:node(path?)` gives a script a node of the scene: `component`, `node`, `exists`, `remove`, `name`, `layer` and `visible`.
- `Scene::RemoveNodeLater()`, `Scene::CopyNode()` and `SceneNode::IsPendingRemoval()`: the same for C++ code, safe to ask for from inside an update or an event.
- The guide topic `scripts` has recipes for spawning, removing and pooling nodes.
