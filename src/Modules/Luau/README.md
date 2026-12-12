# Luau (vendored)

Luau 0.750 by Roblox (MIT, `LICENSE.txt`; it grew out of Lua 5.1 by Lua.org, PUC-Rio, MIT, `lua_LICENSE.txt`) from https://github.com/luau-lang/luau: tag `0.750`, commit `d87dca357ec377579c12e68651356f7d08fbedfb`. Not edited.

- Archive: `https://github.com/luau-lang/luau/archive/refs/tags/0.750.tar.gz`, SHA-256 `a9606cd79527923a1c9fb05678e81bee8fa4b3acc7e15085b965ebfbec2bf99c`. GitHub may re-pack an archive; compare the files when only the sum differs.
- Taken, byte for byte: `VM/`, `Compiler/`, `Ast/`, `Common/`, `Bytecode/` (the compiler writes through its `BytecodeBuilder`), `LICENSE.txt` and `lua_LICENSE.txt`. Left out: `CodeGen/` (the JIT), `Analysis/`, `Config/`, `CLI/`, `Require/`, `Inliner/`, `extern/`, `tests/`, `bench/`, `fuzz/`, `tools/`, upstream's `CMakeLists.txt`, `Sources.cmake` and the dotfiles.

`CMakeLists.txt` of this folder is the engine's: the static targets `Luau.Common`, `Luau.Ast`, `Luau.Bytecode`, `Luau.Compiler` and `Luau.VM`, built only for a target that links them (`EXCLUDE_FROM_ALL`). There is no `CLAUDE.md` anywhere under this folder: the check scripts tell a vendored module by that.

## Pinned flags

| Targets | Flags | Why |
|---------|-------|-----|
| `Luau.VM` | `LUA_USE_LONGJMP=1` (PUBLIC), `-fno-exceptions` (`/EHs-c-`) | the engine has no exceptions; a Lua error is a `longjmp`, which runs no C++ destructor on its way |
| `Luau.Common`, `Luau.Ast`, `Luau.Bytecode`, `Luau.Compiler` | `-fexceptions` (`/EHsc`); on Emscripten also a link option of `Luau.Ast` and `Luau.Compiler` | the parser and the compiler throw inside `luau_compile` and catch there, and the `Common/` headers they instantiate throw |
| `Luau.VM`, `Luau.Compiler` | `BE_DETERMINISTIC_FLOAT_OPTION` | the same arithmetic on every platform, at run time and in the compiler's constant folding |
| `Luau.VM` | `-fno-math-errno`; with MSVC `cl` `/d2ssa-pre-` on `lvmexecute.cpp` | upstream's own flags for the interpreter |
| all | warnings off | vendored |
| all | `-O2` on Emscripten, Debug too | unoptimised, the frames are so big that the browser's call stack ends before Luau's limit of nested C calls: a runaway recursion kills the page instead of being a script error |

Everything else of upstream's options stays at its default: 3-wide float vectors, C++ linkage of the API, no `CodeGen`.

## Platforms

macOS and the web (the pinned Emscripten SDK, Debug and Release, run in headless Chromium) are built; Android and Windows have not been.

## Update

Replace the five folders and the two licence files with the same ones of the new tag and edit nothing in them. Then read the diff of upstream's `CMakeLists.txt` and `Sources.cmake` for a new folder a library needs, a new dependency between the libraries and new options, and update this file and the rows in `THIRD_PARTY_NOTICES.md`.
