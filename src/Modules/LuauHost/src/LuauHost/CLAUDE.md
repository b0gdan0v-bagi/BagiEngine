# LuauHost: declared fields, events, UI elements, reload, profiling, nodes and state

The rest of the module is in `../../CLAUDE.md`.

## Declared fields

`ScriptDeclarations` reads the literal `fields` table of the class a script returns and runs nothing, so that the fields are known while a scene is edited (the values and their schema: `BECore/Scripting/CLAUDE.md`, "Script fields").

```lua
local Patrol = {
    fields = {
        speed = 80,                                    -- the type is that of the literal
        offset = vector.create(0, 16, 0),
        tint = { type = "color", default = "#ff8800" },
        range = { type = "number", default = 100, min = 0, max = 500, tooltip = "pixels" },
        door = { type = "node" },                             -- a link to a node; "nodes" is a list of them
        hint = { type = "node", optional = true },            -- a link that may stay unset
        mode = { type = "choice", options = { "walk", "fly" } },
    },
}
return Patrol                                          -- or `return { fields = { ... } }`
```

- **A link has no default**, being set on each node; what keeps and breaks it is in `BECore/Scripting/CLAUDE.md`, "Script fields". A choice takes a `default` among its `options`, else the first.
- **A link that is not set or names no node** is reported, the unset one unless the field is `optional`. In Play, giving such a field to the instance (at the start, or when its value moves) is one `LOG_ERROR` per link, so it is in `scriptErrors`; the instance runs on and `error` stays empty.
- **Literals only**: a computed value or a class not written out as a table is not followed. What is not understood is a problem with its line and the others stay; a `fields` of another shape declares nothing.
- **Taken names**: a field is a member of `self`, so the hooks, `fields`, `unused`, the methods of an instance, and `emit`, `listen` and `element` are refused.
- **One schema per virtual path** (`Get`), alive while somebody holds it and watching its file meanwhile; `Refresh` reads it where nothing watches. A file that does not parse or is gone leaves the fields it had.

`ScriptComponent` takes the schema of `script` when it is loaded or attached and on a write by name, so `values.<name>` reads and writes while a scene is edited (`scene_get`, `scene_set`, `scene_put`, the inspector):

- **`values`** holds what was written, saved as `<values><item name type value/></values>` and left out when empty; the history and a node file's override take it whole.
- **`declared`** lists every field with what it holds (`{name, type, value, set}`, a choice with its `options`), for a client that asks what it can set. **`warning`** is a text: each declaration problem, each unused value with why (also that the file was never read) and each link that is not set or names no node. Both are made at each read (`IsWriteOnlyValue`), so no save, history or patch holds them.
- **`content_validate`** reports the same from the text the file holds at the call, as warnings (a broken link as the error of its check of references).
- **`script_write` and `script_reload`** answer each script's declaration problems and the unused values of the loaded scenes (`ScriptControl.h`), so that who renames a field hears it at once.

**While a script runs** each declared field is a member of `self` with its effective value, set before `start`, so a `restore` may put its own over it. A `node` field is a node value ("Node values of a script"), `nil` when empty or naming no node (a class member of that name then shows); `nodes` is a list of them from 1 without those that name no node. A link is looked up when its text is set, not each frame: a target removed later is a value whose `exists()` is false.

- A change of `values` (`scene_set`, the inspector, undo, `bagi.set(component, "values.speed", v)`) sets only the members whose value moved and restarts nothing. What a script assigns to `self.speed` is its own: never saved, and kept until that value changes.
- A field is set past metamethods and shadows a member of the class of the same name. A script that froze `self` cannot take a change, which is an error of the instance.
- A reload makes the instance anew with the declarations of the text it read (`ScriptRuntime::Read` refreshes the schema, watched or not).
- Stored values that no field reads are one warning at each start.

## Script events

The scripts of one scene talk by name, apart from `self:on` and the engine's events (`ScriptMessages`, `LuauMessageCalls.cpp`):

```lua
function Score:start() self:listen("scored", self.onScored) end
function Score:onScored(points) end                  -- `self`, then what was sent
function Coin:update(dt) self:emit("scored", 5) end
```

- **`emit` is synchronous and starts nobody:** each listener of the name, the sender's own too, runs in the order of the `listen` calls before it returns; none is no error. A script not started yet hears nothing, so an event sent from `start` reaches only those started before.
- What is sent is passed as it is, a table by reference (one VM per scene). The name is a text of 1 to `kMaxScriptEventNameBytes` bytes and is never interned.
- A listener is called as a handler of `self:on` is (`../../CLAUDE.md`, "Events"), else the event is lost for it. Its subscriptions end with the instance and count with those of `self:on`.
- A listener added during a delivery waits for the next `emit`; one whose instance ended meanwhile is skipped.
- An error of a listener is one of its instance, not of the sender, and names both scripts and nodes. A tripped limit is sticky, so it ends the delivery and reaches the sender too. Listeners that answer each other without end run out of stack.

## A method of the script on a node

```lua
local points, left = self:node("Gold"):call("take", 1)   -- all the results
self:node("Gold"):callScript("assets/scripts/coin.luau", "take", 1)
```

- `node:call` calls a function of the first script of the node, in node order, that has it, inherited and built-in ones too; `node:callScript` names the script by its file, the first of two. It runs as the target: what it listens to and `self:component` are the target's.
- A target not started yet is started first (chunk, fields, `start`), so a node just spawned answers; a disabled one answers too. A pending reload is not taken: the call reaches the instance that is there.
- With several scripts `node:call` asks them in turn, so those before the one that answers start too. A failed one is passed over, and no other is started after a start tripped a limit, which is sticky. An error of the method ends the call: no later script is tried.
- Each refusal names the method and both sides: `not_found` (no `ScriptComponent` or `script`, no script of that file), `unknown_method`, `not_callable` (the target failed, in a start this call made too; a start asked from a `stop` hook; a target whose class chunk is running), `stale_handle` (the node is removed) and `script_error` (the method raised: the target goes on, and the message has its `path:line: message` with no stack, a long one cut in the middle).
- With several and none to answer it is `not_callable` when one of them failed, else `unknown_method`.
- A call that comes back into a script inside its own `start` reaches it half started. Calls without end run out of stack.

## UI elements by name

```lua
local label = self:node("Hud"):element("Total")   -- `self:element(name)`: the canvas of its own node
label.opacity = 0.5
bagi.set(label, "style.visible", false)
label:component("UITextComponent").text = "5"     -- nil for a component it has not
```

- `element` gives the first element of that name, depth first through `children` from the root of the layout of the node's `UICanvasComponent`: inline, screen file and code-added ones, not the items of a list or what a table makes. `nil` for no canvas or no such element; the name is found, never interned.
- An element and its components are object values, one per object (`ScriptElements`). A write tells the canvas what a path write through it does (`OnPropertyWritten("elements")`), so the screen is laid out again.
- Once it is out of the tree, the canvas detached or its node being removed, each use is `stale_handle`. Whether it is in the tree is looked up again only when `UICanvasLayout::GetEditRevision()` moved, so a removal in code shows once the canvas is told (`Invalidate()`).
- `style` is no value by itself (`not_a_value`): name its members by `bagi.get` / `bagi.set`, a path that allocates at each access.

## Hot reload

The file of a script is watched while a component that started it, or failed to, holds it (`FileWatcher`, so not on the web nor where watching is off: there `script_reload`, or a Stop and a new Play in the editor page, reads it again). `script_reload` (`{path?}`) reads the files again in every build: it answers `{scripts: [{path, swapped, error?}]}`. A file a `ScriptComponent` of a loaded scene names but no class holds yet (nothing runs while a scene is edited) gets a row too, with the syntax or read error `content_validate` gives and `swapped` false. `unknown_script` is a path no component names. A read acts only on a changed text.

- The new chunk is compiled and run first. When that fails, or the file is gone, the old code keeps running, `error` of each instance says why and the log gets one line; the running text coming back clears it.
- New code replaces each instance at its next update (a paused or edited scene takes it when it plays): `save()` of the old one when the new class has `restore`, its `stop()`, then a new instance with `start()` and `restore(state)`. Without both methods, or when `save` gives `nil`, it restarts. Subscriptions are the new instance's own.
- An instance that an error stopped is replaced too, and one whose load failed starts: its `save` is tried, its `stop` is not called. A failing `save` or `restore` is an error of the instance, and the old code is still replaced.

## Profiling

`ScriptProfiler` says what of the scripts is hot, over every VM of the process. Off at start; `script_profile` switches it on, in every build, `ENGINE_PROFILER` or not.

- **Hooks:** each `start`, `update`, `fixedUpdate`, `stop`, `save`, `restore` and event handler is counted per script file (a handler's row is named after the event's type, all the listeners of script events share the row `listen`, all the calls of `node:call` the row `call`): calls, total, longest. A time holds all the call did, a hook it caused included.
- **Functions:** no sampling thread (the web has none). The VM's interrupt, always installed for the budgets, at each safepoint (call, return, loop back edge) charges the time since the last one to the script function on top, so a function's time is its own and an engine call it made is part of it. Engine time between hooks is charged to nothing.
- **Zones:** with `BE_PROFILER` each call of a hook is a zone `assets/scripts/x.luau:update`, whether `script_profile` is on or not (`Profiler/CLAUDE.md`).
- **Cost:** on, every safepoint reads the clock, which inflates tight loops: compare times with each other, not with a run that had profiling off.

## Node values of a script

The scene tree as a script edits it. The deferred removal under it is `BECore/Scene/CLAUDE.md`, "Component lifecycle".

```lua
local me = self:node()                        -- own node
local door = self:node("Board/Door")          -- a path from the scene root ("" the root), nil when there is none
door:node("Lock")                             -- a path below the node ("" itself)
door:parent(), door:children()                -- the node above (nil for the root); a list, without nodes being removed
door:worldPosition(point)                     -- the scene place of a point of the box space, (0, 0, 0) by default
door:component("TransformComponent").x = 5    -- the component object of self:component, nil when there is none
door.layer, door.visible                      -- read and write; door.name is read only
door:exists()                                 -- false once removed, never an error
door:remove()                                 -- the node and what is below it
local b = self:spawn("nodes/Bullet", "Board")  -- a node file under a parent (a path or a node value); optional name
local c = self:clone("Board/Template", door)   -- a copy of a node of the scene (a path or a node value), same arguments
```

- **`x`, `y`, `z` of a `TransformComponent` are local** to the nearest node above with one; `worldPosition` composes them, `nil` for a node with none.
- **Which script:** `component("ScriptComponent")` of `self` is the caller's own, of a node value and of `self:find` the node's first. A last argument names one by its file (`self:find(path, type, script)`), `bad_arguments` with another type.
- **A node value is not an object value.** It is its own userdata that names the node by `SceneNode::GetRuntimeId()`, so no reflected field of `SceneNode` shows: a write by reflection would pass its setters by. `bagi.get`, `bagi.set` and `self:on` given one are `bad_arguments`.
- **One value per node** while a script holds it (a weak cache), so `==` and table keys work.
- **A removed node** (by anyone) or one being removed: every member but `exists` and `remove` (which then does nothing) is `stale_handle`, its component objects too, and `self:find`, `self:node` and `self:component` answer `nil` for it.
- **`remove` is deferred:** the script sees the node as gone at once, the engine takes it out at the next safe point of `Scene::Update()`. So a script may remove any node but the root (`bad_arguments`), its own included: the current call runs to its end, and no `update`, `fixedUpdate`, `start` or event follows. `stop` runs when the node leaves, and finds the node's components gone.
- **`spawn` and `clone`** give a generated node, never saved, as the last child of the parent, its components there at once; its scripts start at their first update, in the running frame when the spawn is from one of its earlier hooks. The parent is required, so that nothing follows its spawner by accident. Without a name the node keeps the file's or the source's; a given name is data, interned under the budget of `ScriptHost::InternName`. A clone leaves out generated descendants and those being removed. A file that cannot be read is an error of the call and leaves no node.
- **The ids of a clone** of a source that has any are new texts for the pool, as are its references to them, so they are charged to the same budget: `limit_exceeded` past it, and no node. They are numbered from the id without its `-<n>` (`CopiedIdBase::Unnumbered`), so a clone of a clone takes the freed numbers again.
- **Bounded** by `LuauLimits` for the scripts of one scene: the spawned nodes that are in it, each node of a subtree counted, and the calls of one frame (`limit_exceeded`). A node stops counting when anyone takes it out. A state dump keeps the mark (`SceneNode::IsSpawned()`), so the nodes a load inserts count too.
- **A node file is read once** per scene (`ScriptSpawner`), and again after a `ConfigChangedEvent` or a `ScenesWillRestoreEvent`.
- **`stop` must not edit the tree:** `remove`, `spawn` and `clone` while any `stop` hook runs, while a state dump looks `save` or `restore` up or calls `save`, or by an instance that has ended, are `not_callable`. While a node leaves, the scene also refuses an insert made through a component method (`board:Show`, a write of `prefab`, `world:LoadNow`): one `LOG_ERROR`, nothing inserted.

## Scene systems

`self:sceneSystem(name)` takes the name of a type and gives the object of the scene's system of it (`SceneSystem::GetScriptObject`), `nil` while the scene has made none: a script makes none. One value per system, `stale_handle` once the scene is gone.

## The app calls

`bagi.audio`, `bagi.theme`, `bagi.quality` and `bagi.takeBack` reach services of the app that are no control root (`LuauAppCalls.cpp`):

```lua
bagi.audio.volume("music")                 -- the slider position 0 to 1 of "master", "sfx", "music" or "ui"
bagi.audio.setVolume("music", 0.5)         -- clamped to 0 to 1
bagi.audio.muted("sfx")                    -- also setMuted("sfx", true); a muted level keeps its position
bagi.theme.get()                           -- the current UI theme, "" in an app with no themes
bagi.theme.set("dark")                     -- a theme of config/UIThemes.xml
bagi.quality.set("low")                    -- also get(): "low", "medium" or "high" (RenderQualityConfig)
self:on("BackEvent", function(self)        -- a Back no field, window or C++ handler took
    if self.page == "settings" then bagi.takeBack() end   -- take it, else the app may quit
end)
```

- A level means what it does in `audio_set`, but a finite number past 0 to 1 is clamped: a step up must not fail at the end of the slider.
- An unknown level, theme or quality is `not_found`, so a typo is not silent; a wrong kind or a number that is not finite is `bad_arguments`. No name is interned.
- `takeBack` is true for the first call of a delivery of `BackEvent` and false outside one; the order of Back is in `mobile/CLAUDE.md`.
- Nothing is saved by a call: a script keeps the player's choice in `bagi.store`. A sound level or a theme set while the editor plays stays after Stop, as after `audio_set`; the quality is put back.

## Turns

```lua
place.rotation = 45                                   -- about Z, clockwise on a 2D screen
place.rotation = vector.create(30, 0, 0)              -- the angles x, y, z the inspector shows
bagi.turn.of(45)                                      -- the same two forms as a table x, y, z, w
bagi.turn.about(vector.create(0, 1, 0), 90)           -- about an axis
place.rotation = bagi.turn.mul(step, place.rotation)  -- the turn place.rotation, then step
place:SetRotationDegrees(45)                          -- the 2D turn; GetRotationDegrees() reads it
```

- A written number or `vector` becomes the quaternion in the host (`BECore/Scripting/CLAUDE.md`, "Reads and writes"); a read is always the table.
- In `bagi.turn` (`LuauTurnCalls.cpp`) a wrong kind or a number that is not finite is `bad_arguments`; `mul` answers a unit quaternion, so a turn composed every frame does not drift.

## State as data

A state dump keeps the run state of `ScriptComponent` (`BECore/Dump/CLAUDE.md`, "Run state"):

- A running instance: the state of `math.random`, and what `save` gives when the script has `save` and `restore`. The dump puts the generator back after `save`, so every script of a scene writes the same state and a dump takes nothing from the sequence. `save` may not edit the tree then.
- An instance an error stopped: the error. A load holds the file and leaves it stopped, so a change of the file starts it.
- A load makes a new instance with `start`, and calls `restore` once every node of the dump stands, so that it finds the nodes the script had spawned; one it spawns itself is removed. Both run under `ScriptLoadScope` (no frame budget and no count of the spawns of a frame), and the dumped generator state follows. Globals of the chunks and `bagi.store` are not touched.

`LuauData` (`LuauData.h`) is a value without its VM: booleans, finite numbers, texts without a zero byte, vectors and tables by whole number or text keys, within the limits of that header.

- `LuauVm::ReadData` takes a value and names with its key path what it leaves out. It reads tables raw, so no metamethod of the script runs, and interns nothing. A table held twice comes back as two, and a metatable is lost.
- `LuauVm::MakeData` makes the value again.
- `ReadLuauData` takes untrusted text: what it accepts is within the same limits.
- `LuauVm::GetRandomState` / `SetRandomState` are the state of `math.random`, shared by the scripts of a scene. Luau has no call for it, so `LuauRandom.cpp` reads the VM's `global_State`; no vendored file is edited.
