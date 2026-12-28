# tools/tables

Balance data lives in a spreadsheet; the engine reads XML. This tool turns the CSV sheets of an app into **generated, checked** XML configs of reflected types, checks that nobody edited them by hand and that they are not older than the sheets, and writes sheets back from configs. Standard library only (3.10+); tests in `tools/tables/tests` (pytest) and `tests/BECore/ConfigTableFixtureTest.cpp` (the engine reads the golden files of the Heroes and the roster sets). The tool never knows an app type: every check is made against the schema JSON of the app (`tools/schema/export_schema.py`).

| File | Purpose |
|------|---------|
| `tables.py` | The commands `fetch`, `import`, `export` and `check`; `build_documents` is the one pipeline of `import` and of the stale check; `main(argv)` is importable, so tests call it without a subprocess |
| `fetch.py` | One sheet from its Google export link: the URL, the opener (http and https only), one `FetchError` message per kind of failure |
| `schema_source.py` | The schema for `import`, `export` and `check --csv-dir`: a JSON file, or a built app asked through `tools/schema/export_schema.py` |
| `manifest.py` | The manifest: `ConfigSpec`, `TableSpec` (with `refs`, `children`, `parent`, `key`, `gid`), `Manifest` (the configs and the spreadsheet id) and their refusals |
| `table_tree.py` | The manifest against the schema: for each table its element type, columns, id, referenced tables and child tables (`Table`, `ConfigTree`) |
| `table_export.py` | A config read back into the cells of its sheets (`export_config`), the inverse of `table_import` and `xml_out`; `ExportError` names the place in the XML |
| `table_import.py` | The sheets read into rows, then the cross-table pass (ids, references, parents, map keys) and the children placed in their parents |
| `schema_model.py` | The schema JSON to the **columns** of a table: own and inherited fields (parent first), a nested object or a pair as dotted names, a scalar map as one column, the kinds the import cannot read kept with a reason |
| `cells.py` | One cell and its column to the XML text the serializers write, or one `CellError` (`parse_cell`); `parse_key` holds the key rules of a map cell, and a child's key column goes through `parse_cell`, both ending in the same helpers |
| `csv_table.py` | The sheet file (`read_sheet`, `write_sheet`), the A1 address of a cell |
| `xml_out.py` | The document text, the body hash, the generated header |
| `tables_common.py` | The manifest version, the id and gid patterns, the cell separators, the Sheets URL templates and the fetch timeout, the error cap, the header text, `write_all` (all or nothing), the exit codes (the names of the XML and the codes come from `tools/schema/schema_common.py`) |

```bash
python3 engine/tools/tables/tables.py fetch  --manifest tables.json --csv-dir sheets [--spreadsheet ID] [--base-url URL] [--timeout SECONDS]
python3 engine/tools/tables/tables.py import --manifest tables.json --csv-dir sheets --out-dir config  (--schema schema.json | --exe BUILT_GAME | --preset P --app G [--root R])
python3 engine/tools/tables/tables.py export --manifest tables.json --out-dir config --csv-dir sheets (the schema source of `import`) [--force]
python3 engine/tools/tables/tables.py check  --manifest tables.json --out-dir config [--csv-dir sheets (the schema source of `import`)]
```

`import` takes the schema from exactly one source. `--exe` or `--preset P --app G` (the executable `build/<P>/bin/<G>` of the repository `R`, default the engine's) start the built app and ask it (`--startup-timeout`); an app that is not built, does not start, refuses `schema` or gives another schema version is exit 2 with what to do, never a skip: a tool that writes configs does not skip. `check` prints `ok <path>` for each good config and is the entry point of an app's CI: `be_add_app_tables_check(NAME <ctest name> MANIFEST <file> OUT_DIR <dir> [CSV_DIR <dir> SCHEMA <file>])` in the app's CMakeLists registers it as a ctest entry (`cmake/BagiEngine.cmake`; `CSV_DIR` and `SCHEMA` come together and switch on the stale check below, an app commits its schema file made by `tools/schema/export_schema.py`).

Exit 0 ok, 1 errors in the data, a hand-edited or stale config, a sheet in the way of `export` or a sheet that could not be fetched, 2 a bad command line, manifest, schema, sheet file or config file that is missing or not XML.

## The manifest

```json
{"version": 1, "spreadsheet": "1AbC-dEf_0123",
 "configs": [{"file": "Roster", "type": "RosterConfig", "tables": [
   {"field": "factions", "sheet": "Factions", "gid": "0", "id": "id"},
   {"field": "units", "sheet": "Units", "id": "id",
    "refs": {"faction": "Factions", "allies": "Units"},
    "children": [
      {"field": "levels", "sheet": "UnitLevels", "parent": "unit", "id": "id"},
      {"field": "perks", "sheet": "Perks", "parent": "unit", "key": "tier"}]}]}]}
```

`file` is the stem written as `<out-dir>/<file>.xml`, `type` the reflected root type, `field` a list field of it whose element is an object, `sheet` the file `<csv-dir>/<sheet>.csv` (one sheet is one table of the whole manifest), `id` the column that must be unique and non-empty (optional; the sheet must have it). `spreadsheet` and `gid` (optional, for `fetch` only) say where a sheet comes from: the spreadsheet id is the part of the link between `/d/` and `/edit`, no secret and no key; `gid` is the number after `#gid=` of the tab (a number or its digits as text, one per table). An unknown key is an error and the message lists what that kind of table takes. A reference lives in the manifest, never in reflection (it has no `ref` attribute).

## References and child tables

- **`refs`** `{"<column>": "<sheet>"}`: the cells of that column (a scalar, an optional scalar, or a list of scalars in one cell) must be ids of the target table, which declares `id` and may be in another config. The column and the target's id are of one kind (a manifest error, exit 2). A table may reference itself. An unknown id is `Units!D3 (faction): unknown id 'frst' in Factions (did you mean 'frost'?)`, in a list `item 2: unknown id ...`. An empty cell of a non-required column is no reference.
- **`children`**: the same keys as a table plus `parent`, the header of the sheet column that holds the id of the parent row (the parent declares `id`; nested to any depth). `field` is a direct field of the parent's element: a **list of objects** (rows become `<levels><item .../></levels>` in the parent's item) or a **map of objects** with an integer, string, enum or bool key, which also needs `key`, the header of the key column (rows become `<entry key=".." .../>`; a key repeated under one parent is an error naming the first cell). `parent` and `key` are columns of the sheet and no fields of the element. Rows keep the order of the sheet, also when the rows of two parents interleave; a parent without rows gets no element (the field keeps its default); an unknown or empty parent id is an error with the cell.
- **One run checks all sheets of all configs**: the id index is built first, then references, parents and keys are resolved, and every error is listed (up to `MAX_ERRORS`); nothing is written when there is one. A reference to a table whose own id cell or id column failed is not reported as unknown (the first error is the cause). The header comment lists every sheet of a config in tree order. A manifest without `refs` and `children` writes the same bytes as before.

## The sheet and the cells

- The first row is the header; a column is a field name, a nested object or a `pair` of scalars by value is dotted (`stats.hp`, `span.first`, `span.second`). A column with an empty header or one starting with `#` is a note and is skipped; so is a row that is blank in every column. UTF-8 with or without a BOM, `\n` or `\r\n`.
- A header that names no column, or twice the same one, is an error; a field the sheet has no column for keeps its default, unless it is `required` (or is the manifest's `id`: a sheet without that column is an error of the sheet). An empty cell of a `required` field is an error; an empty cell of any other field is absent (the field keeps its default, an `optional` stays empty). A `required` nested object whose columns are all empty in a row is an error at the first of its columns the sheet has; a `required` pair needs both cells (each half reports its own empty cell).
- Kinds: `bool` (`true`/`false`/`1`/`0` in any case, so Sheets' `TRUE` works), integers by width (no `3.0`, `1e3`, thousands separators), `float`/`double` (no `nan`/`inf`; a decimal comma is refused with a message that says so), `string`, `enum` (the exact name), `optional` of these, a `list` of these in **one cell** separated by `;` (every item is checked, the field's `range` applies to each), a **map** of such a key (string, integer, enum, bool; not a float) to a scalar in one cell `width=640;height=480` (key and value split on the first `=`; an empty item or key, a missing `=`, an empty value or a repeated key is an error that says `item N`; `range` applies to the values). `range` is inclusive and, in a `pair`, applies to each half. Cells are trimmed, strings too.
- Any other kind is an error at the header with its reason: `variant`, `pointer`, `opaque`, `value`, an `optional` list or object, a list of lists, a list of pairs, a pair of non-scalars, a map with a float key, a list or map of objects the manifest does not claim in `children`, and a list of objects inside a nested object by value.
- An error is `<sheet>!<A1> (<column>): <message>`, e.g. `Heroes!E4 (hp): 300 is above the range [1, 200]`; the row is counted in the file (the header is row 1). All errors of a run are listed, up to `MAX_ERRORS`, and **nothing is written** when there is one (a config is written under a temp name and renamed).

## The generated file

The root element is named like the root type (`schema_to_xsd.py` binds a file by it), one `<item .../>` per row inside the list field (a child's rows nested as above). The second line is a comment with the sheets and `body-sha256`, the SHA-256 of the bytes after that line (it only finds an edit). `check` reads each config of the manifest and reports a missing file, a missing header or a body that no longer matches ("edited by hand"); line endings an editor changed count as an edit.

**The stale check.** `check --csv-dir <sheets>` with a schema source also runs the import of the sheets in memory (`build_documents`, the same code as `import`, so the two cannot disagree) and reports a config whose bytes differ ("stale"): the hash finds a hand edit and cannot see a sheet that changed without a re-import. A sheet with an error is reported as the import reports it, exit 1; without `--csv-dir` the schema arguments are a usage error (exit 2), and `check` without them is as before, so the existing CI entries stay.

**A generated config is never edited by hand, the table is.** An app keeps `tables.json` and the CSV in its own repository and runs the tool there; the engine's own configs are not generated by it. The hook `.claude/hooks/bagi-content-guard.py` denies a Write, Edit or MultiEdit of any existing `.xml` whose first 4 KB hold `GENERATED by tools/tables` (the one thing it blocks; a test pins that the marker is part of `HEADER_PREFIX`); a write through Bash is not seen. The editor's config sessions (`src/Widgets/ConfigEditor/`) refuse to save such a file too, `doc_save` included.

## Google Sheets

`fetch` downloads every table of the manifest, children too, into `<csv-dir>/<sheet>.csv` (the folder is created). Only the standard library, no key and no sign-in: the spreadsheet must be shared **Share > Anyone with the link > Viewer**. A table with a `gid` is asked by `<base>/spreadsheets/d/<id>/export?format=csv&gid=<gid>`, one without by the tab named like its `sheet` through `<base>/spreadsheets/d/<id>/gviz/tq?tqx=out:csv&sheet=<name>`; `<base>` is `https://docs.google.com`, `--base-url` replaces it (a proxy, a test server; `http` and `https` only, `file:` is never opened, a redirect included). Prefer `gid`: for a tab name Google does not know the name form answers the first tab, so a typo is caught only by the import's column checks.

Every failure is its own message with the sheet named (not shared or a wrong id, a timeout, a host that does not answer, an HTTP status, an empty or non-UTF-8 answer, an answer over the size cap); all sheets are tried and **nothing is written when one fails**, so the CSV folder is all of one fetch or what it was. The bytes are written as received, so a diff of the CSV in git is the data and nothing else. `import` never touches the network: the committed CSV folder is the offline copy that CI and tests read, and a fetch is a deliberate step whose diff is the review.

A sheet in a locale with a decimal comma (`1,5`) is refused by the import with a message that says so; set the spreadsheet's locale to one with a point (File > Settings).

## Export

`export` is the way from a config back to sheets, for an app whose data began as XML and for taking a config to a designer. It reads the XML **config** (generated or hand-written, never the old CSV) by the same manifest and schema as the import and writes one CSV per table (children too) in `--csv-dir`, columns in the schema's order with a nested object as dotted columns; notes are not written.

- **The rule: a value is exported only when the import reads the cell back as the same value**, so export then import gives the same config. What cannot be written is an error `<file>.xml: <place>: <message>` (the place is a path such as `units[3]/levels[1]/@hp`), all errors of all configs are listed and nothing is written: a text the import would trim, split or refuse (a leading space, `;` in a list item, `=` in a map key, an empty text that is present, a value outside its `range`), an attribute or element no column or child table claims (a field the tool cannot import, a typo), an empty list or object element, a root that is not the manifest's type. A value in another spelling comes back in the import's form (`TRUE` of a sheet is `true`, `+5` is `5`), so a hand-written config exports too.
- **A sheet that exists is replaced only with `--force`** (exit 1 and a list otherwise): the designer's notes and the order of the columns are not in the config and are lost. A config file that is missing, not XML or has a `<!DOCTYPE` is exit 2.
- **No reference or duplicate-id check at export**: those are the import's checks of the sheets, and the next `import` runs them on what `export` wrote. `--startup-timeout` is accepted and ignored with `--schema`.
- Reading XML needs a working `pyexpat`; `import` and `check` do not parse XML.
