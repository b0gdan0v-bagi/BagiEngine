# wasm_size

What takes the size of a web build's `.wasm`: by section and, under `code`, by namespace, class and function. Standard library only (Python 3.10+), nothing here names a game. Its own folder because `tools/web/CLAUDE.md` is at its budget; the tests are **pytest** (`.venv/bin/python -m pytest tools/web/wasm_size/tests`; the other tests of `tools/web` are unittest).

| File | Purpose |
|------|---------|
| `wasm_reader.py` | The sections, the byte range of each function body (`index` = imported functions + position), the data segments and the `name` section's function names. `WasmError` is the one error of the folder; every malformed input names its offset |
| `wasm_names.py` | The names: symbol map, `name` section, `func[<index>]`; the demangler. "Names" below |
| `wasm_tree.py` | `split_name` (a demangled name to namespaces, classes and a leaf) and `build_tree` (`Node`, `to_json` / `from_json`); the grouping rules are in its docstring, in the order the code applies them |
| `wasm_size.py` | The command line: `tree <wasm> [--symbols FILE] [--depth 3] [--top 15] [--min-bytes N] [--json FILE]` and `report <wasm or tree.json> --html FILE [--symbols FILE] [--min-bytes N]` (the page of "The page"; a path that ends in `.json` is a tree saved by `tree --json`, which takes no `--symbols`; `--min-bytes` folds the leaves below it into one row, and a page over 20 MB says so). `main(argv)` returns the exit code (0, or 1 with one line `wasm_size: <reason>` on stderr); the `.wasm` is only read, `report` writes only FILE. `compare` comes next to them |
| `report.py`, `report_template.html` | `build_report(tree, min_bytes)` puts the tree JSON and the two scripts in place of the `/*@NAME@*/` markers of the template; the escaping of the JSON is in its docstring |
| `report_layout.js`, `report_page.js` | The page's logic without the DOM (the squarified layout, formats, node by path, search) and the DOM script that draws it |
| `tests/` | `wasm_fixtures.py` writes `.wasm` bytes (no binary is committed); `conftest.py` makes a fake demangler (a script in a temp folder); the one test of the SDK's real `llvm-cxxfilt` is skipped without the SDK. `report_smoke.py` is the browser smoke of a page (run by the Playwright venv's interpreter, not collected by pytest) |

## Names

- **Release has none in the file:** emcc's link strips the `name` section, so a Release link writes the map `<Game>.html.symbols` (`--emit-symbol-map`, `cmake/BagiWeb.cmake`; one `index:name` per line, index = function index of the `.wasm`, imports included). It sits beside the page and is never packaged, so the download does not change. `wasm_size.py` finds it beside the `.wasm` (`.html.symbols`, `.symbols`, `.js.symbols`).
- **Debug has them:** it links with `-g`, so the `name` section stays (32 MB in a 206 MB file) and is the fallback. With neither, functions are `func[<index>]` under `(unnamed)` and the command warns once to build a Release web preset again.
- **The demangler is the SDK's `llvm-cxxfilt`** (then `llvm-cxxfilt` / `c++filt` on `PATH`), not our own: an Itanium demangler is large and a machine that builds a page has the SDK. Without one the names stay mangled under `(not demangled)` and the command warns once.

## The tree

- **The leaves add up to the file size, or `build_tree` raises:** the root is the file with `code`, `data`, every other section by its name and `(headers)` (the 8 header bytes, the section headers and the code section's count). A function's bytes are its body, size LEB included.
- **Names with no namespace** go under `(C and runtime)` (C code: SDL, stb, Box2D's `b2*`), `(static init)`, `(unnamed)` or `(not demangled)`. The namespaces are read from the names; nothing is hard-coded.
- **JSON format 1:** `{"format": 1, "file", "size", "root": {"name", "size", "count", "children": [...]}}`, children by size then name, `count` = functions below. A saved tree of another format is refused; bump `JSON_FORMAT` when a field changes.
- **A report never fails a build: there is no size limit** (owner's decision, 2026-11-14). The command only reports.

## The page

- **No network, no library, no SVG:** one file that opens from disk. The treemap is absolutely positioned `div`s (SVG needs the `http://www.w3.org/2000/svg` namespace string, and the page must hold no URL at all, so no row in `THIRD_PARTY_NOTICES.md`); `test_report.py` checks the page for `http`, `src=`, `href=`, `url(`. Switch to SVG only if a page of thousands of tiles proves slow: the layout functions do not change.
- **The data is the format-1 JSON as it is,** in `<script type="application/json" id="report-data">`; the page refuses another `format` with a message in the status line. A saved page therefore holds a tree that `Node.from_json` reads back.
- **Names are data:** a function name can hold `<`, quotes or `</script>`, so the page script puts a name into the DOM by `textContent` or a property, never into markup, and `report.py` escapes the JSON for the script element.
- **Tested:** `report_layout.js` under node (`test_report_layout.py`, skipped without node), `report_page.js` in a fake `document` under node (`test_report_page.py`) and, with the Playwright venv installed, in headless Chromium by `tests/report_smoke.py` (clicks, zoom, the tree, the search; the same test file runs it). The look (colours, labels, the nesting depth) is checked by eye.
- **To look at it:** `python3 tools/web/wasm_size/wasm_size.py report build/web-release/bin/<Game>.wasm --html /tmp/size.html`, then open the file. With no symbol map beside the `.wasm` (a file linked before the map was written) the functions are `func[<index>]`.
