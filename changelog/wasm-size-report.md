# Web: no report of what takes the size of the .wasm by namespace, class and function

- Version: 0.45.27
- Entry: wasm-size-report
- Date: 2026-12-10
- Bump: patch

## Added
- `tools/web/wasm_size/wasm_size.py`: `tree` (the size of a web build's `.wasm` by section and, under code, by namespace, class and function), `report --html` (a treemap page with search), `compare` (the diff of two builds, text, JSON or a page) and `size` (the bytes of the `.wasm` and `.data`). Adapt: nothing; it works on any game's web build.
- `/perf` benchmark `web-size` (group `web`): the size of the web release build, run only when its `requires` command finds the Emscripten SDK; a benchmark of the perf set may now name `requires`. Adapt: none.

## Changed
- A non-Debug web link writes the symbol map `<Game>.html.symbols` beside the page (never packaged; the download does not change), so a Release `.wasm` has function names for the report. Adapt: none.
