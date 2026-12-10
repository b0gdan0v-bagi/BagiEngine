# wasm_size

What takes the size of a web build's `.wasm`: by section and, under `code`, by namespace, class and function. Standard library only (Python 3.10+), nothing here names a game. Its own folder because `tools/web/CLAUDE.md` is at its budget; the tests are **pytest** (`.venv/bin/python -m pytest tools/web/wasm_size/tests`; the other tests of `tools/web` are unittest).

| File | Purpose |
|------|---------|
| `wasm_reader.py` | The sections, the byte range of each function body (`index` = imported functions + position), the data segments and the `name` section's function names. `WasmError` is the one error of the folder; every malformed input names its offset |
| `wasm_names.py` | The names: symbol map, `name` section, `func[<index>]`; the demangler. "Names" below |
| `wasm_tree.py` | `split_name` (a demangled name to namespaces, classes and a leaf) and `build_tree` (`Node`, `to_json` / `from_json`); the grouping rules are in its docstring, in the order the code applies them |
| `wasm_size.py` | The command line: `tree <wasm> [--symbols FILE] [--depth 3] [--top 15] [--min-bytes N] [--json FILE]`. `main(argv)` returns the exit code (0, or 1 with one line `wasm_size: <reason>` on stderr); the `.wasm` is only read. A sub-command from the start: `report` and `compare` come next to `tree` |
| `tests/` | `wasm_fixtures.py` writes `.wasm` bytes (no binary is committed); `conftest.py` makes a fake demangler (a script in a temp folder); the one test of the SDK's real `llvm-cxxfilt` is skipped without the SDK |

## Names

- **Release has none in the file:** emcc's link strips the `name` section, so a Release link writes the map `<Game>.html.symbols` (`--emit-symbol-map`, `cmake/BagiWeb.cmake`; one `index:name` per line, index = function index of the `.wasm`, imports included). It sits beside the page and is never packaged, so the download does not change. `wasm_size.py` finds it beside the `.wasm` (`.html.symbols`, `.symbols`, `.js.symbols`).
- **Debug has them:** it links with `-g`, so the `name` section stays (32 MB in a 206 MB file) and is the fallback. With neither, functions are `func[<index>]` under `(unnamed)` and the command warns once to build a Release web preset again.
- **The demangler is the SDK's `llvm-cxxfilt`** (then `llvm-cxxfilt` / `c++filt` on `PATH`), not our own: an Itanium demangler is large and a machine that builds a page has the SDK. Without one the names stay mangled under `(not demangled)` and the command warns once.

## The tree

- **The leaves add up to the file size, or `build_tree` raises:** the root is the file with `code`, `data`, every other section by its name and `(headers)` (the 8 header bytes, the section headers and the code section's count). A function's bytes are its body, size LEB included.
- **Names with no namespace** go under `(C and runtime)` (C code: SDL, stb, Box2D's `b2*`), `(static init)`, `(unnamed)` or `(not demangled)`. The namespaces are read from the names; nothing is hard-coded.
- **JSON format 1:** `{"format": 1, "file", "size", "root": {"name", "size", "count", "children": [...]}}`, children by size then name, `count` = functions below. A saved tree of another format is refused; bump `JSON_FORMAT` when a field changes.
- **A report never fails a build: there is no size limit** (owner's decision, 2026-11-14). The command only reports.
