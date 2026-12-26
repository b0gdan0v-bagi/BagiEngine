# LuauHost: the Luau binding of the script host, and `ScriptComponent`

The one code that includes a header of the vendored Luau (`src/Modules/Luau`). It turns Luau values into `ScriptValue` and back over `IScriptHost` and holds no reflection rule: handles, writes, calls, codes and lifetimes are those of `BECore/Scripting/CLAUDE.md`. Public headers only declare `lua_State`. `be_link_engine` links it whole into every executable.

`LuauVm` owns one state over a borrowed host: `Run(chunk, source)`, `CallGlobal(name)`, `SetGlobal(name, handle)` (how C++ gives a script an object it attached) and the script classes below. A script reaches `bagi`, `input` and the frozen standard library ("The sandbox") within the budgets of "Limits". `print` and `warn` write to the engine log, not to stdout. A compile or run error is a value; no script text may make the VM panic or assert. Main thread.

## Limits

`LuauLimits` (defaults in one place; 0 switches one off) bounds what the scripts of a VM take, and `LuauGuard` spends it. Going over is a run error `chunk:line: script limit: ...`, and the VM serves the next call. `GetTrippedLimit` says which one the last call hit.

- **Steps** are safepoints (calls, returns, loop turns) counted by the VM's interrupt, so the verdict is the same on every machine. **Time** is the backstop for native work between safepoints: the clock is read every so many safepoints and at the first one after a big allocation.
- **One allowance per outermost entry from C++.** A nested entry (a handler run by an engine method a script called) shares it.
- **The frame** has a second budget over the method and event calls of one `FrameArena` frame; `Run`, `LoadClass` and a method call made with `LuauAllowance::Call` are outside it, so a reload works in a spent frame. A call made when it is spent is refused at its first safepoint; `IsFrameBudgetSpent` lets the caller not make it.
- **A trip is sticky:** until the outermost entry returns, every safepoint raises again, and a call that returned normally is still an error, so `pcall` and coroutines do not swallow it.
- **The memory cap** counts the blocks the VM holds, what is not yet collected included, and is enforced **only while script code or Luau's library runs**. It is suspended in the binding's members, the event delivery and the error handler, where C++ objects live that a memory error would jump over; what they give may pass the cap, and the script's next own allocation fails. A refused allocation trips the limit and collects all garbage at the next outermost entry.
- Compiling is outside the cap, and an engine method is not bounded by any of this: what it does with its arguments is its own.

**In a scene** a limit error is an error of the instance like any other ("The component").

- **A spent frame** calls no `start`, `update`, `fixedUpdate` or handler until the next one, with one warning and no error: the call that spent it got the error, and an event that arrives meanwhile is lost. `stop`, `save` and `restore` belong to a removal, a reload or a state dump, which cannot wait, so they are outside the frame budget.
- **A memory error also drops the instance** (no `stop` or `save` later), so that its `self` can be collected. What it put into globals or the class table stays until the class is released or the scene dies, and the cap is shared: the script that allocates next gets the error, which need not be the one that holds the memory.
- **What the engine keeps for a script** is not in the cap and is bounded apart: `self:on` and `self:listen` subscriptions per instance (`limit_exceeded`) and the new texts interned into the `PoolString` pool, by writes (`BECore/Scripting/CLAUDE.md`) and by the names of `bagi.vars.set`, each with a budget.

## The sandbox

The library is Luau's own, which has no file, network or process access and no way to load code, so nothing is removed from it. `bagi`, `input` ("Script API") and the methods of an instance ("The component") are all a script reaches of the engine; `LuauSandboxTest` lists every name, and a Luau update that adds one fails there until someone judges it.

- **Frozen:** the globals, each library table and the string metatable. The globals a chunk writes go to a table that reads the frozen one, **shared by all the chunks of the VM** (scripts of a scene are not isolated from each other); `_G` is the frozen table, so `_G.name = v` is an error. The sandbox freezes only the library tables that are globals, so the binding makes the tables inside `bagi` read-only itself. The environment is not a `safeenv`: a chunk would keep the value a global had when it loaded.
- **`setfenv` refuses level 0:** it would replace the globals that every chunk loaded later takes, other scripts and hot reloads too.
- **Work with no safepoint is refused or cut**, since neither budget sees it (`LuauSandbox.cpp`): a search whose text length times needle or pattern length is over `kMaxSearchWork` (`string.find`, `match`, `gmatch`, `gsub`, `split`), a `table.sort` without comparator over long strings, and a library function given to `table.sort`, `foreach` or `foreachi`. Other library work is linear in what the memory cap lets a script hold. A library function set as a metamethod that native code calls is not covered.
- **`print` and `warn`** write so many lines a frame between them (one warning then, the rest dropped) and cut each at what a log line takes.
- A script file over `kMaxScriptSourceBytes` is not read (`ReadScriptSource`).

## Script classes

A script file is a chunk that returns a table, the class:

```lua
local Spin = { speed = 90 }                 -- the class: defaults
function Spin:start() end
function Spin:update(dt) end                -- also fixedUpdate(dt), stop()
function Spin:save() return {} end          -- optional, with restore: state kept over a reload and a state dump
function Spin:restore(state) end
return Spin
```

C++ loads the class (`LoadClass`), makes instances of it (`NewInstance`: a table that reads the class through `__index`, so a write to `self` stays in the instance; with an `ILuauInstanceHost` and a number also the methods of "The component" and "Events") and calls methods by name; which methods there are (`HasMethod`, inherited ones too) is a question to ask once, not each frame. What C++ keeps (a class, an instance, a returned value) is a `LuauRef`, released when dropped; the VM outlives it. `CheckSyntax` compiles without running, and needs no VM.

Every method of `LuauVm` may be called while a script runs (a handler run by a method the script called, from a coroutine too): the call goes on the thread that is in C++ now (`LuauBinding::Running`), which also keeps endless re-entry a "stack overflow" error. A method called from C++ cannot yield.

## The component

`<component type="ScriptComponent" script="assets/scripts/x.luau"/>` runs a script file on its node; `script` is a virtual path. `values` holds what was written into the fields the script declares. Three members are read only and never saved: `error` (the last error of the instance), `warning` (unused values, bad declarations, unset and broken links) and `declared` (hidden), all in `scene_get` (`src/LuauHost/CLAUDE.md`, "Declared fields").

- A node holds any number of them, the same file twice too: each has its own instance, `values`, `error`, `enabled` and run, and they start and run their hooks in their order on the node.
- One `ScriptSystem` per scene owns the VM, the `ScriptHost` over the roots of the control API and the loaded classes. A class is shared by the components of a path and dropped with the last one, so the file is read again when a new one starts (a Stop and a new Play).
- **Nothing runs at attach:** the first update of a playing scene, or an earlier `node:call`, loads the file and calls `start`, so editing runs no script. Then `fixedUpdate(dt)` and `update(dt)`, which a disabled component and an inactive scene do not get. Which of the two there are is asked once, after `start`.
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

Scripts talk to each other by `self:emit` and `self:listen` and by `node:call`: `src/LuauHost/CLAUDE.md`, "Script events" and "A method of the script on a node".

Nodes (`self:node`, `spawn`, `remove`) and UI elements by name (`self:element`): `src/LuauHost/CLAUDE.md`, as are the app's sound levels, UI theme, 3D quality and Back (`bagi.audio`, `bagi.theme`, `bagi.quality`, `bagi.takeBack`).

Such a component is one value however it was asked for. A write through it calls the component's `OnPropertyWritten`, and may write `PoolString` fields; a component that left the live tree is `stale_handle`. The `app` root stays as registered.

## Hot reload

A running script takes the new text of its file, or keeps the old code: `src/LuauHost/CLAUDE.md`.

## Profiling

`script_profile` counts the hooks and functions of the scripts: `src/LuauHost/CLAUDE.md`.

## Control methods

`ScriptControl.h` holds the contract of `script_list`, `script_read`, `script_write`, `script_reload`, `script_guide`, `script_profile` and `script_log`.

- `script_guide` is what an MCP server tells a model about this program's API (`ScriptGuide.cpp`, over the `schema` answer): an index, or the annotation of one type, since every type's stubs are too large for a model. The index also names the paths to canvas elements, which are no components and whose style and colours the stubs type as `any`. An MCP server puts one line in front of the index that sends to the guide topic `scripts`, which says how a script runs.
- A write is a file on disk at once: a script is no document with an edit history, and a reload reads the file, so Undo does not take a write back. It goes where the editor's saves go: with `--project` into the project folder, with `--content-overlay` into the copy. A client writes scripts and nothing else.
- A text that does not compile is written too: the client mends the file it sees.
- `script_write` with `old` changes one place of a file, so that a fix of a line does not send the whole text again. A place that is not unique is refused, not guessed.
- `script_state` (`ScriptState.h`) reads and writes `self` of a running instance. It works outside a protected call (`LuauVm::Access`), so it uses raw accesses alone: none raises or runs a metamethod or a function of the script.
- `script_log` is what `log_since` does not keep: every line this module logged, `print` and `warn` included. A line is chosen by the folder of its log site, so what another module says about a script is not there. Without `mark` it is cut as `log_since` is, since the whole history is too large for a model; a mark asks for its whole span.

## Events

```lua
function Door:start()
    self:on("ActionEvent", self.onAction)                                  -- a global event by its name
    self:on(self:find("Board", "BoardComponent"), "changed", self.onChange) -- an event member of an object
end
function Door:onAction(event) end -- event.action, value, node: Events/CLAUDE.md "The node of an event"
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

`bagi.vars` is the UI variables (`UIVars`, `.claude/rules/ui-controls.md`), how a script reads a text field and sets what a toggle or a slider shows. No control root does it, since a root without interning could not take a new name:

```lua
bagi.vars.get("name", "")                  -- the text; the default for one nobody set, else nil
bagi.vars.set("volume", 7.5)               -- a text, a number or a boolean; nil removes
```

A read finds the name and never interns it. An empty name or another value type is `bad_arguments`; a text no text field could hold, a new name a content file could not load, new names past the binding's budget and a new variable in a table that holds `LuauLimits::variables` of them are `limit_exceeded`, nothing written.

`bagi.charts` (`add`, `limit`, `clear`, `grid`, `cell`) feeds the series and grids a chart draws (`UIChartData`, `.claude/rules/ui-charts.md`), with the refusals of `bagi.vars` and its budget of new names.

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
| `UIColor` | read: a table `r`, `g`, `b`, `a`, and `token` (no `@`) when it has one. Written as a colour text (`"#RRGGBB"`, `"@primary"`) or such a table, `token` winning |
| object | userdata |
| struct, list (of a method call) | a table by field name, a list from 1; given ones are read raw (`BECore/Scripting/CLAUDE.md`, "Calls") |
| node, `NodeId`, component (of a method call) | a node value, a component its object value; a link outside the script's scene is left out of the result, a `NodeId` there is a removed node |
| empty `Optional`, `void` | `nil`; a `nil` argument leaves an `Optional` out, and writing `nil` is `unsupported_type` |

A `vector` and a table do not say which math value they are: the field, the path (`IScriptHost::MathTypeAt`) or the parameter does. The double types keep double precision, so a `vector`, which holds floats, is refused for them.

A write of a `Quat` field or path also takes degrees, a number or a `vector`; a parameter does not. `bagi.turn` makes such tables: `src/LuauHost/CLAUDE.md`, "Turns".

## Lua errors are longjmp

The VM is built with `LUA_USE_LONGJMP`: `lua_error`, `luaL_error` and `luaL_check*` jump over C++ destructors. So every `lua_CFunction` that reaches C++ state is `LuauBinding::Shell` around a member that pushes the message and returns `kRaise`; its locals die with the return and only the shell raises. Do not call a raising function anywhere else, but in the plain functions of `LuauVm.cpp` (interrupt, error handler, call trampoline, method installer, event delivery) and of `LuauSandbox.cpp` (the replaced library functions), which hold no object with a destructor that frees anything. A memory error can come from any allocation, so the code that does hold such objects runs with the cap suspended ("Limits"). Outside a protected call (the methods of `LuauVm`) an error is a panic, so nothing there may raise: a script can freeze the table its globals go to.

## Allocations

**Where the zero-allocation line is:** the script tier allocates in the VM and collects garbage; the engine side of a hook call allocates nothing in a steady frame; a scene with no script pays nothing. After the first use, reading, writing and calling scalars and `vector` values through cached objects, `self:component`, `self:find`, `input:down`, `input:axis` and calling a method of an instance allocate nothing in the engine or in the VM. A struct argument and an out list of a method cost the engine nothing either. A table of a math value or of a result, a text and the table of an event allocate in the VM; a refusal allocates in both.

Tests: `tests/BECore/Luau*Test.cpp` and `Script*Test.cpp`; the engine's allocation counts need `macos-profile`, the VM's do not. Fuzzed: script files by `FuzzScriptSource`, the host by `FuzzScriptCall` (`tests/Fuzz/CLAUDE.md`).
