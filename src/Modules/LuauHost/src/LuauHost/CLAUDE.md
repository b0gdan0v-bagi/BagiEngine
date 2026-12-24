# LuauHost: hot reload, profiling, node values and state as data

The rest of the module is in `../../CLAUDE.md`, whose section names the text below refers to.

## Hot reload

The file of a script is watched while a component that started it, or failed to, holds it (`FileWatcher`, so not on the web nor where watching is off). `script_reload` (`{path?}`) reads the files again in every build: it answers `{scripts: [{path, swapped, error?}]}`. A file a `ScriptComponent` of a loaded scene names but no class holds yet (nothing runs while a scene is edited) gets a row too, with the syntax or read error `content_validate` gives and `swapped` false; the file is read once per path, never at attach. `unknown_script` is a path no component names. A read acts only on a changed text.

- The new chunk is compiled and run first. When that fails, or the file is gone, the old code keeps running, `error` of each instance says why and the log gets one line; the running text coming back clears it.
- New code replaces each instance at its next update (a paused or edited scene takes it when it plays): `save()` of the old one when the new class has `restore`, its `stop()`, then a new instance with `start()` and `restore(state)`. Without both methods, or when `save` gives `nil`, it restarts. Subscriptions are the new instance's own.
- An instance that an error stopped is replaced too, and one whose load failed starts: its `save` is tried, its `stop` is not called. A failing `save` or `restore` is an error of the instance, and the old code is still replaced.

**On a web page** nothing watches files. `script_reload` (over the control link, so a web Debug build) or, in the editor page, a Stop and a new Play read them again, from the page's own file system. The browser's console gets each line of an error's stack trace as an error of its own, so a smoke that expects one allows them all.

## Profiling

`ScriptProfiler` says what of the scripts is hot, over every VM of the process. Off at start; `script_profile` switches it on, in every build, `ENGINE_PROFILER` or not.

- **Hooks:** each `start`, `update`, `fixedUpdate`, `stop`, `save`, `restore` and event handler is counted per script file (a handler's row is named after the event's type): calls, total, longest. A time holds all the call did, a hook it caused included.
- **Functions:** no sampling thread (the web has none). The VM's interrupt, always installed for the budgets, at each safepoint (call, return, loop back edge) charges the time since the last one to the script function on top, so a function's time is its own and an engine call it made is part of it. Engine time between hooks is charged to nothing.
- **Zones:** with `BE_PROFILER` each call of a hook is a zone `assets/scripts/x.luau:update`, whether `script_profile` is on or not (`Profiler/CLAUDE.md`).
- **Cost:** off, a hook and a safepoint each pay a check of the flag. On, every safepoint reads the clock and looks the function up, which inflates tight loops: compare the times with each other, not with a run that had profiling off.

## Node values of a script

The scene tree as a script edits it. The deferred removal under it is `BECore/Scene/CLAUDE.md`, "Component lifecycle".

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
- **Bounded** by `LuauLimits` for the scripts of one scene: the spawned nodes that are in it, each node of a subtree counted, and the calls of one frame (`limit_exceeded`). A node stops counting when anyone takes it out. Spawned nodes that a load of a state dump inserts are not counted, only those that `start` or `restore` spawns.
- **A node file is read once** per scene (`ScriptSpawner`), and again after a `ConfigChangedEvent` or a `ScenesWillRestoreEvent`.
- **`stop` must not edit the tree:** `remove`, `spawn` and `clone` while any `stop` hook runs, while a state dump calls `save`, or by an instance that has ended, are `not_callable`.
- The nodes handed out are the runtime's (`ScriptNodes`), which answers as the `ILuauNodeHost` of its VM; a VM whose instance host has none gives its instances no `node`.

Tests: `tests/BECore/ScriptNodeTest.cpp`, `ScriptSpawnTest.cpp`.

## State as data

What a state dump keeps of a script (`BECore/Dump/CLAUDE.md`, "Run state") is the run state of `ScriptComponent`:

- A running instance: the state of `math.random`, and what `save` gives when the script has `save` and `restore`. The dump puts the generator back after `save`, so every script of a scene writes the same state and a dump takes nothing from the sequence. `save` may not edit the tree then.
- An instance an error stopped: the error. A load holds the file and leaves it stopped, so a change of the file starts it.
- A load makes a new instance: `start`, `restore`, then the dumped generator state, under `ScriptLoadScope` (no frame budget and no count of the spawns of a frame). Globals of the chunks and `bagi.store` are not touched.

`LuauData` (`LuauData.h`) is a value without its VM: booleans, finite numbers, texts without a zero byte, vectors and tables by whole number or text keys, within the limits of that header.

- `LuauVm::ReadData` takes a value and names with its key path what it leaves out. It reads tables raw, so no metamethod of the script runs, and interns nothing. A table held twice comes back as two, and a metatable is lost.
- `LuauVm::MakeData` makes the value again. Both suspend the memory cap, since a memory error would jump over their C++ objects.
- `ReadLuauData` takes untrusted text: what it accepts is within the same limits.
- `LuauVm::GetRandomState` / `SetRandomState` are the state of `math.random`, shared by the scripts of a scene. Luau has no call for it, so `LuauRandom.cpp` reads the VM's `global_State`; no vendored file is edited.

Tests: `tests/BECore/LuauDataTest.cpp`, `StateDumpScriptTest.cpp`.
