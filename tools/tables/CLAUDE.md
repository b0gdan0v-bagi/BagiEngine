# tools/tables

Balance data lives in a spreadsheet; the engine reads XML. This tool turns the CSV sheets of a game into **generated, checked** XML configs of reflected types and checks that nobody edited them by hand. Standard library only (3.10+); tests in `tools/tables/tests` (pytest) and `tests/BECore/ConfigTableFixtureTest.cpp` (the engine reads the golden files of the Heroes and the roster sets). The tool never knows a game type: every check is made against the schema JSON of the game (`tools/schema/export_schema.py`).

| File | Purpose |
|------|---------|
| `tables.py` | The commands `import` and `check`; `main(argv)` is importable, so tests call it without a subprocess |
| `manifest.py` | The manifest: `ConfigSpec`, `TableSpec` (with `refs`, `children`, `parent`, `key`) and their refusals |
| `table_tree.py` | The manifest against the schema: for each table its element type, columns, id, referenced tables and child tables (`Table`, `ConfigTree`) |
| `table_import.py` | The sheets read into rows, then the cross-table pass (ids, references, parents, map keys) and the children placed in their parents |
| `schema_model.py` | The schema JSON to the **columns** of a table: own and inherited fields (parent first), a nested object or a pair as dotted names, a scalar map as one column, the kinds the import cannot read kept with a reason |
| `cells.py` | One cell and its column to the XML text the serializers write, or one `CellError`; the one place of the key rules of a map |
| `csv_table.py` | The sheet file, the A1 address of a cell |
| `xml_out.py` | The document text, the body hash, the generated header |
| `tables_common.py` | The cell separators, the error cap, the header text, the exit codes (the names of the XML and the codes come from `tools/schema/schema_common.py`) |

```bash
python3 engine/tools/tables/tables.py import --manifest tables.json --schema schema.json --csv-dir sheets --out-dir config
python3 engine/tools/tables/tables.py check  --manifest tables.json --out-dir config
```

Exit 0 ok, 1 errors in the data or a hand-edited config, 2 a bad command line, manifest, schema or sheet file.

## The manifest

```json
{"version": 1,
 "configs": [{"file": "Roster", "type": "RosterConfig", "tables": [
   {"field": "factions", "sheet": "Factions", "id": "id"},
   {"field": "units", "sheet": "Units", "id": "id",
    "refs": {"faction": "Factions", "allies": "Units"},
    "children": [
      {"field": "levels", "sheet": "UnitLevels", "parent": "unit", "id": "id"},
      {"field": "perks", "sheet": "Perks", "parent": "unit", "key": "tier"}]}]}]}
```

`file` is the stem written as `<out-dir>/<file>.xml`, `type` the reflected root type, `field` a list field of it whose element is an object, `sheet` the file `<csv-dir>/<sheet>.csv` (one sheet is one table of the whole manifest), `id` the column that must be unique and non-empty (optional; the sheet must have it). An unknown key is an error and the message lists what that kind of table takes. A reference lives in the manifest, never in reflection (it has no `ref` attribute).

## References and child tables

- **`refs`** `{"<column>": "<sheet>"}`: the cells of that column (a scalar, an optional scalar, or a list of scalars in one cell) must be ids of the target table, which declares `id` and may be in another config. The column and the target's id are of one kind (a manifest error, exit 2). A table may reference itself. An unknown id is `Units!D3 (faction): unknown id 'frst' in Factions (did you mean 'frost'?)`, in a list `item 2: unknown id ...`. An empty cell of a non-required column is no reference.
- **`children`**: the same keys as a table plus `parent`, the header of the sheet column that holds the id of the parent row (the parent declares `id`; nested to any depth). `field` is a direct field of the parent's element: a **list of objects** (rows become `<levels><item .../></levels>` in the parent's item) or a **map of objects** with an integer, string, enum or bool key, which also needs `key`, the header of the key column (rows become `<entry key=".." .../>`; a key repeated under one parent is an error naming the first cell). `parent` and `key` are columns of the sheet and no fields of the element. Rows keep the order of the sheet, also when the rows of two parents interleave; a parent without rows gets no element (the field keeps its default); an unknown or empty parent id is an error with the cell.
- **One run checks all sheets of all configs**: the id index is built first, then references, parents and keys are resolved, and every error is listed (up to `MAX_ERRORS`); nothing is written when there is one. A reference to a table whose own id cell or id column failed is not reported as unknown (the first error is the cause). The header comment lists every sheet of a config in tree order. A manifest without `refs` and `children` writes the same bytes as before.

## The sheet and the cells

- The first row is the header; a column is a field name, a nested object or a `pair` of scalars by value is dotted (`stats.hp`, `span.first`, `span.second`). A column with an empty header or one starting with `#` is a note and is skipped; so is a row that is blank in every column. UTF-8 with or without a BOM, `\n` or `\r\n`.
- A header that names no column, or twice the same one, is an error; a field the sheet has no column for keeps its default, unless it is `required` (or is the manifest's `id`: a sheet without that column is an error of the sheet). An empty cell of a `required` field is an error; an empty cell of any other field is absent (the field keeps its default, an `optional` stays empty). A `required` nested object whose columns are all empty in a row is an error at the first of its columns the sheet has; a `required` pair needs both cells (each half reports its own empty cell).
- Kinds: `bool` (`true`/`false`/`1`/`0` in any case, so Sheets' `TRUE` works), integers by width (no `3.0`, `1e3`, thousands separators), `float`/`double` (no `nan`/`inf`; a decimal comma is refused with a message that says so), `string`, `enum` (the exact name), `optional` of these, a `list` of these in **one cell** separated by `;` (every item is checked, the field's `range` applies to each), a **map** of such a key (string, integer, enum, bool; not a float) to a scalar in one cell `width=640;height=480` (key and value split on the first `=`; an empty item or key, a missing `=`, an empty value or a repeated key is an error that says `item N`; `range` applies to the values). `range` is inclusive. Cells are trimmed, strings too. The engine's `range` check does not reach the elements of a `pair`, so there the tool is the only guard.
- Any other kind is an error at the header with its reason: `variant`, `pointer`, `opaque`, `value`, an `optional` list or object, a list of lists, a list of pairs, a pair of non-scalars, a map with a float key, a list or map of objects the manifest does not claim in `children`, and a list of objects inside a nested object by value.
- An error is `<sheet>!<A1> (<column>): <message>`, e.g. `Heroes!E4 (hp): 300 is above the range [1, 200]`; the row is counted in the file (the header is row 1). All errors of a run are listed, up to `MAX_ERRORS`, and **nothing is written** when there is one (a config is written under a temp name and renamed).

## The generated file

The root element is named like the root type (`schema_to_xsd.py` binds a file by it), one `<item .../>` per row inside the list field (a child's rows nested as above). The second line is a comment with the sheets and `body-sha256`, the SHA-256 of the bytes after that line (it only finds an edit). `check` reads each config of the manifest and reports a missing file, a missing header or a body that no longer matches ("edited by hand"); line endings an editor changed count as an edit.

**A generated config is never edited by hand, the table is.** A game keeps `tables.json` and the CSV in its own repository and runs the tool there; the engine's own configs are not generated by it.

## Not here yet

Google Sheets, the live schema from a built game, export back to CSV, a hot-reload test and the guide page.
