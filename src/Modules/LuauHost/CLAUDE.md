# LuauHost: the Luau binding of the script host

The one code that includes a header of the vendored Luau (`src/Modules/Luau`). It turns Luau values into `ScriptValue` and back over `IScriptHost` and holds no reflection rule: handles, writes, calls, codes and lifetimes are those of `BECore/Scripting/CLAUDE.md`. Public headers only declare `lua_State`. Only `BagiEngineTests` links it.

`LuauVm` owns one state over a borrowed host: `Run(chunk, source)`, `CallGlobal(name)` and `SetGlobal(name, handle)` (how C++ gives a script an object it attached). The standard libraries are open and **there is no sandbox and no limit on time or memory**: trusted scripts only. A compile or run error is a value; no script text may make the VM panic or assert. Main thread.

## Script API

```lua
local player = bagi.root("game").player    -- the roots of the control API
player.hp = player.hp + 1                  -- a field
player.weapon.ammo = 0                     -- an object held by value
player:Heal(5)                             -- a BE_FUNCTION method
bagi.get(player, "items[2].name")          -- a path with indexes and keys
bagi.set(player, "slots[0]", 3)
```

- One handle is one Lua value, so `==` compares objects. A detached object stays a value and each use of it is `stale_handle`.
- A field wins over a method of the same name. An unknown member is the error `not_found`, not `nil`.
- A list, a map or a pointer is `not_a_value` as a member: name an element with `bagi.get` / `bagi.set`.

An error is the string `<chunk>:<line>: <ScriptStatus name>: <message>`, caught by `pcall`.

An editor completes and type-checks scripts from LuaLS stubs of the running game's schema (`tools/schema/CLAUDE.md`), so a change of this API or of the value table changes `tools/schema/schema_to_luals.py` too:

```bash
python3 tools/schema/export_schema.py --preset macos-debug --game BagiStress --out build/schema.json
python3 tools/schema/schema_to_luals.py build/schema.json --out build/luals/bagi.d.lua
```

## Values

| Engine | Luau |
|--------|------|
| bool | `boolean` |
| integer, float | `number`. Given to the engine, a whole number within +-2^53 is an integer (an integer field takes it), any other a double. An integer beyond that is not read: `out_of_range` |
| text, enum by name | `string`; a number is not taken for a text |
| `Vec2`, `Vec3`, `IVec2` | `vector`; `Vec2` and `IVec2` need `z` 0 |
| `Vec4`, `Quat`, `Rect`, `Color` | a table with every field of the type by name |
| object | userdata |
| empty `Optional`, `void` | `nil`; a `nil` argument leaves an `Optional` out, and writing `nil` is `unsupported_type` |

A `vector` and a table do not say which math value they are: the field, the path (`IScriptHost::MathTypeAt`) or the parameter does.

## Lua errors are longjmp

The VM is built with `LUA_USE_LONGJMP`: `lua_error`, `luaL_error` and `luaL_check*` jump over C++ destructors. So every `lua_CFunction` is `LuauBinding::Shell` around a member that pushes the message and returns `kRaise`; its locals die with the return and only the shell raises. Do not call a raising function anywhere else. Outside a protected call (the methods of `LuauVm`) an error is a panic, so nothing there may raise: a script can freeze the globals.

## Allocations

After the first use, reading, writing and calling scalars and `vector` values through cached objects allocate nothing in the engine or in the VM. A table of a math value and a text allocate in the VM; a refusal allocates in both.

Tests: `tests/BECore/LuauHostTest.cpp`; the allocation cases count in `macos-profile` only.
