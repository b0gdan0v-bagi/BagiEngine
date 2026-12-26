# Several scripts on a node

- Version: 1.34.0
- Entry: script-several-per-node
- Date: 2026-12-24
- Bump: minor

## Added
- A node holds several `ScriptComponent`s, each with its own file, values, error and enable. They start and update in their order on the node; Move up and Move down in the inspector and `scene_move_component` change it, with undo.
- `node:callScript(file, ...)` calls one script of a node by its file; `node:call` takes the first script that has the function.
- An instance of a node file names one of several scripts as `components[script=<file>]` in a `<patch-set>` or `<patch-remove>`.
- `script_state` takes `index` or `script` to choose the script, and `scene_add_component` answers the `index` of the new component.
- `IComponent::AllowsSeveral()` and `GetInstanceLabel()`, `SceneNode::MoveComponent()` and `SceneNode::RemoveComponent(IComponent&)`.

## Changed
- Experimental: adding a `ScriptComponent` to a node that has one adds a second; it used to replace the first.
- `RemoveComponent()` and `ReplaceComponent()` of `NodeFileStructure.h`, which edit the XML of a node file, take the ordinal of the component: pass 0 for the first. `ComponentListPut::removed` of `SceneControlPutPlan.h` holds the components instead of their class names.
