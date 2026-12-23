# LuauHost: the Luau binding of the script host, and `ScriptComponent`

The one code that includes a header of the vendored Luau (`src/Modules/Luau`). It turns Luau values into `ScriptValue` and back over `IScriptHost` and holds no reflection rule: handles, writes, calls, codes and lifetimes are those of `BECore/Scripting/CLAUDE.md`. Public headers only declare `lua_State`. `be_link_engine` links it whole into every executable.

`LuauVm` owns one state over a borrowed host: `Run(chunk, source)`, `CallGlobal(name)`, `SetGlobal(name, handle)` (how C++ gives a script an object it attached) and the script classes below. A script reaches `bagi`, `input` and the frozen standard library ("The sandbox") within the budgets of "Limits". `print` writes to the engine log, not to stdout. A compile or run error is a value; no script text may make the VM panic or assert. Main thread.

## Limits

`LuauLimits` (defaults in one place; 0 switches one off) bounds what the scripts of a VM take, and `LuauGuard` spends it. Going over is a run error `chunk:line: script limit: ...`, and the VM serves the next call. `GetTrippedLimit` says which one the last call hit.

- **Steps** are safepoints (calls, returns, loop turns) counted by the VM's interrupt, so the verdict is the same on every machine. **Time** is the backstop for native work between safepoints: the clock is read every so many safepoints and at the first one after a big allocation.
- **One allowance per outermost entry from C++.** A nested entry (a handler run by an engine method a script called) shares it.
- **The frame** has a second budget over the method and event calls of one `FrameArena` frame; `Run`, `LoadClass` and a method call made with `LuauAllowance::Call` are outside it, so a reload works in a spent frame. A call made when it is spent is refused at its first safepoint; `IsFrameBudgetSpent` lets the caller not make it.
- **A trip is sticky:** until the outermost entry returns, every safepoint raises again, and a call that returned normally is still an error, so `pcall` and coroutines do not swallow it.
- **The memory cap** counts the blocks the VM holds, what is not yet collected included, and is enforced **only while script code or Luau's library runs**. It is suspended in the binding's members, the event delivery and the error handler, where C++ objects live that a memory error would jump over; what they give may pass the cap, and the script's next own allocation fails. A refused allocation trips the limit and collects all garbage at the next outermost entry.
- Compiling is outside the cap, and an engine method is not bounded by any of this: what it does with its arguments is its own.

**In a scene** a limit error is an error of the instance like any other ("The component").

- **A spent frame** calls no `start`, `update`, `fixedUpdate` or handler until the next one, with one warning and no error: the call that spent it got the error, and an event that arrives meanwhile is lost. `stop`, `save` and `restore` belong to a removal or a reload, which cannot wait, so they are outside the frame budget.
- **A memory error also drops the instance** (no `stop` or `save` later), so that its `self` can be collected. What it put into globals or the class table stays until the class is released or the scene dies, and the cap is shared: the script that allocates next gets the error, which need not be the one that holds the memory.
- **What the engine keeps for a script** is not in the cap and is bounded apart: `self:on` subscriptions per instance (`limit_exceeded`) and the new texts interned into the `PoolString` pool (`BECore/Scripting/CLAUDE.md`).

## The sandbox

The library is Luau's own, which has no file, network or process access and no way to load code, so nothing is removed from it. `bagi`, `input` ("Script API") and the methods of an instance ("The component") are all a script reaches of the engine; `LuauSandboxTest` lists every name, and a Luau update that adds one fails there until someone judges it.

- **Frozen:** the globals, each library table and the string metatable. The globals a chunk writes go to a table that reads the frozen one, **shared by all the chunks of the VM** (scripts of a scene are not isolated from each other); `_G` is the frozen table, so `_G.name = v` is an error. The sandbox freezes only the library tables that are globals, so the binding makes `bagi.store` read-only itself. The environment is not a `safeenv`: a chunk would keep the value a global had when it loaded.
- **`setfenv` refuses level 0:** it would replace the globals that every chunk loaded later takes, other scripts and hot reloads too.
- **Work with no safepoint is refused or cut**, since neither budget sees it (`LuauSandbox.cpp`): a search whose text length times needle or pattern length is over `kMaxSearchWork` (`string.find`, `match`, `gmatch`, `gsub`, `split`), a `table.sort` without comparator over long strings, and a library function given to `table.sort`, `foreach` or `foreachi`. Other library work is linear in what the memory cap lets a script hold. A library function set as a metamethod that native code calls is not covered.
- **`print`** writes so many lines a frame (one warning then, the rest dropped) and cuts each at what a log line takes.
- A script file over `kMaxScriptSourceBytes` is not read (`ReadScriptSource`).

## Script classes

A script file is a chunk that returns a table, the class:

```lua
local Spin = { speed = 90 }                 -- the class: defaults
function Spin:start() end
function Spin:update(dt) end                -- also fixedUpdate(dt), stop()
function Spin:save() return {} end          -- optional, with restore: state kept over a reload
function Spin:restore(state) end
return Spin
```

The VM knows none of these names. C++ loads the class (`LoadClass`), makes instances of it (`NewInstance`: a table that reads the class through `__index`, so a write to `self` stays in the instance; with an `ILuauInstanceHost` and a number also the methods of "The component" and "Events") and calls methods by name; which methods there are (`HasMethod`, inherited ones too) is a question to ask once, not each frame. What C++ keeps (a class, an instance, a returned value) is a `LuauRef`, released when dropped; the VM outlives it. `CheckSyntax` compiles without running, and needs no VM.

Every method of `LuauVm` may be called while a script runs (a handler run by a method the script called, from a coroutine too): the call goes on the thread that is in C++ now (`LuauBinding::Running`), which also keeps endless re-entry a "stack overflow" error. A method called from C++ cannot yield.

## The component

`<component type="ScriptComponent" script="assets/scripts/x.luau"/>` runs a script file on its node; `script` is a virtual path. `error` (read only, never saved) holds the last error of the instance, so `scene_get` and the inspector show it.

- One `ScriptSystem` per scene owns the VM, the `ScriptHost` over the roots of the control API and the loaded classes. A class is shared by the components of a path and dropped with the last one, so the file is read again when a new one starts (a Stop and a new Play).
- **Nothing runs at attach:** the first update of a playing scene loads the file and calls `start`, so editing runs no script. Then `fixedUpdate(dt)` and `update(dt)`, which a disabled component and an inactive scene do not get. Which of the two there are is asked once, after `start`.
- `stop` is called when a started instance leaves: its component is detached (the death of the scene too) or `script` is written. It runs inside `OnDetached`, so it **must not edit the tree**. Quitting the application destroys no scene, so no `stop` runs then.
- **An error** (load or a hook) sets `error`, is one `LOG_ERROR` with path and line, and stops that instance with no further call, `stop` included, until `script` is written, the file changes or the component is attached anew. Others and the frame go on. A failing `stop` of an instance that left is only logged.
- A write of `script` by name stops the instance and starts the new file at the next update, a script's write of its own too; the same text written again restarts. An inspector write does not name its field, so it restarts only on another path.
- A hook may remove its own component or node through a method it calls: both live until the call returns, then nothing more of it runs. The VM outlives its scene while a call is on the stack.
- `content_validate` reports a missing script file and a syntax error (`ReportProblems`, nothing runs), in node files too.

An instance reaches components by two methods of its own; a member of the class of the same name wins (of `on` too):

```lua
self:component("TransformComponent")               -- of its node; nil when there is none
self:find("Board/Door", "AudioSourceComponent")    -- of another node of the scene, the path from its root
```

Nodes (`self:node`, `spawn`, `remove`): `src/LuauHost/CLAUDE.md`.

Such a component is one value however it was asked for. A write through it calls the component's `OnPropertyWritten`, and may write `PoolString` fields; a component that left the live tree is `stale_handle`. The `app` root stays as registered.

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

## Control methods

`ScriptControl.h` holds the contract of `script_list`, `script_read`, `script_write`, `script_reload`, `script_guide`, `script_profile` and `script_log`.

- `script_guide` is what an MCP server tells a model about this program's API (`ScriptGuide.cpp`, over the `schema` answer): an index, or the annotation of one type, since every type's stubs are too large for a model. The index also names the paths to canvas elements, which are no components and whose style and colours the stubs type as `any`. The Python servers put `tools/control/guide/scripts.md` in front of the index.
- A write is a file on disk at once: a script is no document with an edit history, and a reload reads the file, so Undo does not take a write back. It goes where the editor's saves go: with `--project` into the project folder, with `--content-overlay` into the copy. A client writes scripts and nothing else.
- A text that does not compile is written too: the client mends the file it sees.
- `script_log` is what `log_since` does not keep: every line this module logged, `print` included. A line is chosen by the folder of its log site, so what another module says about a script is not there. Without `mark` it is cut as `log_since` is, since the whole history is too large for a model; a mark asks for its whole span, which `script_run` counts on.

## Events

```lua
function Door:start()
    self:on("ActionEvent", self.onAction)                                  -- a global event by its name
    self:on(self:find("Board", "BoardComponent"), "changed", self.onChange) -- an event member of an object
end
function Door:onAction(event) end                                          -- event.action, event.value
```

- The handler is `fn(self, event)`; `event` is a new table of the payload's reflected fields (`PushLuauTable`), a copy: writing it changes nothing.
- It is called while the component is enabled and its scene active; an event that arrives otherwise, or in a spent frame ("Limits"), is lost, not queued. Unlike a hook it also runs while the app is paused, when something emits then.
- The subscriptions end with the instance, before its `stop` and at its error, so a subscription belongs in `start`; a restart subscribes anew. A handler may end its own instance.
- What can be subscribed is what `EventSubscriptions` can (`Events/CLAUDE.md`), with its names as the error codes; a failing handler is an error of the instance, as of a hook.

## Script API

```lua
local player = bagi.root("app").player    -- the roots of the control API
player.hp = player.hp + 1                  -- a field
player.weapon.ammo = 0                     -- an object held by value
player:Heal(5)                             -- a BE_FUNCTION method
bagi.get(player, "items[2].name")          -- a path with indexes and keys
bagi.set(player, "slots[0]", 3)
```

- One handle is one Lua value, so `==` compares objects. A detached object stays a value and each use of it is `stale_handle`.
- A field wins over a method of the same name. An unknown member is the error `not_found`, not `nil`.
- A list, a map or a pointer is `not_a_value` as a member: name an element with `bagi.get` / `bagi.set`.

The global `input` is what is held of the action map (`BECore/Input/CLAUDE.md`, "Input actions"), for polling; a press is the event `ActionEvent` ("Events"):

```lua
input:down("Jump")                         -- is the action held
input:axis("MoveX")                        -- -1 to 1
```

A name the map does not have is `not_found`, not `false`: a typo must not be silent. The name is found, never interned.

`bagi.store` keeps booleans, numbers and texts between launches, one store for every VM (`BECore/Save/CLAUDE.md`, "The script store"); a bad name or value is `bad_arguments`, over a limit `limit_exceeded`:

```lua
bagi.store.get("best", 0)                  -- the default for an unknown name, else nil
bagi.store.set("best", 12)                 -- nil removes
bagi.store.clear()
```

An error is the string `<chunk>:<line>: <ScriptStatus name>: <message>`, caught by `pcall`. A run error that reaches C++ is `<chunk>:<line>: message` followed by the stack trace; an error value with no position, or that is no string, gets the line that raised it.

An editor completes and type-checks scripts from LuaLS stubs of the running app's schema (`tools/schema/CLAUDE.md`), so a change of this API or of the value table changes `tools/schema/schema_to_luals.py` and `ScriptGuide.cpp`, which writes the same annotations, too, and the script guide of the MCP servers `tools/control/guide/scripts.md`, which also retells the lifecycle, the events and the errors above:

```bash
python3 tools/schema/export_schema.py --preset macos-debug --app BagiStress --out build/schema.json
python3 tools/schema/schema_to_luals.py build/schema.json --out build/luals/bagi.d.lua
```

## Values

| Engine | Luau |
|--------|------|
| bool | `boolean` |
| integer, float | `number`. Given to the engine, a whole number within +-2^53 is an integer (an integer field takes it), any other a double. An integer beyond that is not read: `out_of_range` |
| text, enum by name | `string`; a number is not taken for a text |
| `Vec2`, `Vec3`, `IVec2` | `vector`; `Vec2` and `IVec2` need `z` 0 |
| `Vec4`, `Quat`, `Rect`, `Color`, `Vec2d`, `Vec3d`, `Vec4d`, `Quatd` | a table with every field of the type by name |
| object | userdata |
| empty `Optional`, `void` | `nil`; a `nil` argument leaves an `Optional` out, and writing `nil` is `unsupported_type` |

A `vector` and a table do not say which math value they are: the field, the path (`IScriptHost::MathTypeAt`) or the parameter does. The double types keep double precision, so a `vector`, which holds floats, is refused for them.

## Lua errors are longjmp

The VM is built with `LUA_USE_LONGJMP`: `lua_error`, `luaL_error` and `luaL_check*` jump over C++ destructors. So every `lua_CFunction` that reaches C++ state is `LuauBinding::Shell` around a member that pushes the message and returns `kRaise`; its locals die with the return and only the shell raises. Do not call a raising function anywhere else, but in the plain functions of `LuauVm.cpp` (interrupt, error handler, call trampoline, method installer, event delivery) and of `LuauSandbox.cpp` (the replaced library functions), which hold no object with a destructor that frees anything. A memory error can come from any allocation, so the code that does hold such objects runs with the cap suspended ("Limits"). Outside a protected call (the methods of `LuauVm`) an error is a panic, so nothing there may raise: a script can freeze the table its globals go to.

## Allocations

**Where the zero-allocation line is:** the script tier allocates in the VM and collects garbage; the engine side of a hook call allocates nothing in a steady frame; a scene with no script pays nothing. After the first use, reading, writing and calling scalars and `vector` values through cached objects, `self:component`, `self:find`, `input:down`, `input:axis` and calling a method of an instance allocate nothing in the engine or in the VM. A table of a math value, a text and the table of an event allocate in the VM; a refusal allocates in both.

Tests: `tests/BECore/LuauHostTest.cpp` (the binding), `LuauScriptTest.cpp` (classes and calls), `LuauLimitsTest.cpp`, `LuauSandboxTest.cpp`, `ScriptLimitsTest.cpp`, `ScriptComponentTest.cpp`, `ScriptInputTest.cpp`, `ScriptReloadTest.cpp`, `ScriptControlTest.cpp`, `ScriptGuideTest.cpp` and `ScriptProfileTest.cpp`; the engine's allocation counts need `macos-profile`, the VM's do not. Fuzzed: script files by `FuzzScriptSource`, the host by `FuzzScriptCall` (`tests/Fuzz/CLAUDE.md`).
