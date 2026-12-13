# Scripting: prototypes in Luau with an agent, the hit moved to C++

- Version: 0.49.13
- Entry: script-prototype-tier
- Date: 2026-12-13
- Bump: patch

## Added
- `IScriptHost` (`BECore/Scripting/`): an in-process bridge for a script language over reflection, and its
  Luau binding (module `LuauHost`, Luau 0.750 vendored in `src/Modules/Luau`).
- `ScriptComponent` runs a `.luau` file on its node, with hot reload, on desktop and web.
- Limits for scripts: steps and time per call and per frame, a memory cap per scene, a frozen standard
  library.
- Control methods and agent tools to read, write, reload, run and profile scripts, and a script API guide.
- LuaLS stubs generated from the schema, `tools/control/bagi_equivalence.py` to compare a script with its
  C++ port, and `apply_edits.py --as-game`.

## Changed
- Every game executable links Luau, so web pages grow (about 0.3 MB gzipped for `BagiDemo`) and the
  third-party notices of a release gain its two rows.
- The `schema` control answer names Math types in `object` of an opaque type.
