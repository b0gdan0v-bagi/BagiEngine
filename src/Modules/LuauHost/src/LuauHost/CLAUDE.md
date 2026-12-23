# Node values of a script

The scene tree as a script edits it. The rest of the binding and of `ScriptComponent` is `../../CLAUDE.md`; the deferred removal under it is `BECore/Scene/CLAUDE.md`, "Component lifecycle".

```lua
local me = self:node()                        -- own node
local door = self:node("Board/Door")          -- a path from the scene root ("" the root), nil when there is none
door:node("Lock")                             -- a path below the node ("" itself)
door:component("TransformComponent").x = 5    -- the component object of self:component, nil when there is none
door.layer, door.visible                      -- read and write; door.name is read only
door:exists()                                 -- false once removed, never an error
door:remove()                                 -- the node and what is below it
```

- **A node value is not an object value.** It is its own userdata that names the node by `SceneNode::GetRuntimeId()`, so no reflected field of `SceneNode` shows: a write by reflection would pass its setters by. `bagi.get`, `bagi.set` and `self:on` given one are `bad_arguments`.
- **One value per node** while a script holds it (a weak cache), so `==` and table keys work.
- **A removed node** (by anyone) or one being removed: every member but `exists` is `stale_handle`, its component objects too, and `self:find`, `self:node` and `self:component` answer `nil` for it.
- **`remove` is deferred:** the script sees the node as gone at once, the engine takes it out at the next safe point of `Scene::Update()`. So a script may remove any node but the root (`bad_arguments`), its own included: the current call runs to its end, and no `update`, `fixedUpdate`, `start` or event follows. `stop` runs when the node leaves, and finds the node's components gone.
- **`stop` must not edit the tree:** `remove` while any `stop` hook runs, or by an instance that has ended, is `not_callable`.
- The nodes handed out are the runtime's (`ScriptNodes`), which answers as the `ILuauNodeHost` of its VM; a VM whose instance host has none gives its instances no `node`.

Tests: `tests/BECore/ScriptNodeTest.cpp`.
