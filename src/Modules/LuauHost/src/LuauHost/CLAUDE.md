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
local b = self:spawn("nodes/Bullet", "Board")  -- a node file under a parent (a path or a node value); optional name
local c = self:clone("Board/Template", door)   -- a copy of a node of the scene (a path or a node value), same arguments
```

- **A node value is not an object value.** It is its own userdata that names the node by `SceneNode::GetRuntimeId()`, so no reflected field of `SceneNode` shows: a write by reflection would pass its setters by. `bagi.get`, `bagi.set` and `self:on` given one are `bad_arguments`.
- **One value per node** while a script holds it (a weak cache), so `==` and table keys work.
- **A removed node** (by anyone) or one being removed: every member but `exists` is `stale_handle`, its component objects too, and `self:find`, `self:node` and `self:component` answer `nil` for it.
- **`remove` is deferred:** the script sees the node as gone at once, the engine takes it out at the next safe point of `Scene::Update()`. So a script may remove any node but the root (`bad_arguments`), its own included: the current call runs to its end, and no `update`, `fixedUpdate`, `start` or event follows. `stop` runs when the node leaves, and finds the node's components gone.
- **`spawn` and `clone`** give a generated node, never saved, as the last child of the parent, its components there at once; its scripts start at their first update, in the running frame when the spawn is from one of its earlier hooks. The parent is required, so that nothing follows its spawner by accident. Without a name the node keeps the file's or the source's; a given name is data, interned under the budget of `ScriptHost::InternName`. A clone leaves out generated descendants and those being removed. A file that cannot be read is an error of the call and leaves no node.
- **The ids of a clone** of a source that has any are new texts for the pool, as are its references to them, so they are charged to the same budget: `limit_exceeded` past it, and no node. They are numbered from the id without its `-<n>` (`CopiedIdBase::Unnumbered`), so a clone of a clone takes the freed numbers again.
- **Bounded** by `LuauLimits` for the scripts of one scene: the spawned nodes that are in it, each node of a subtree counted, and the calls of one frame (`limit_exceeded`). A node stops counting when anyone takes it out.
- **A node file is read once** per scene (`ScriptSpawner`), and again after a `ConfigChangedEvent` or a `ScenesWillRestoreEvent`.
- **`stop` must not edit the tree:** `remove`, `spawn` and `clone` while any `stop` hook runs, or by an instance that has ended, are `not_callable`.
- The nodes handed out are the runtime's (`ScriptNodes`), which answers as the `ILuauNodeHost` of its VM; a VM whose instance host has none gives its instances no `node`.

Tests: `tests/BECore/ScriptNodeTest.cpp`, `ScriptSpawnTest.cpp`.
