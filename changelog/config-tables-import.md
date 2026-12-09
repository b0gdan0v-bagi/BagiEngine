# Balance data is edited in XML by hand: no import of tables (CSV, Google Sheets) into typed configs

- Version: 0.45.12
- Entry: config-tables-import
- Date: 2026-12-09
- Bump: patch

## Added
- `tools/tables/`: balance tables as CSV (a folder, or a Google Sheets spreadsheet by its CSV export link, `fetch`) imported into a game's reflected configs, checked against the schema of the game (ranges and required fields, references between tables, child tables, maps and pairs), with `import`, `check` and `export` (an import, an export and an import again give the same bytes). A generated config carries a hash header, so a hand edit is found. Adapt: a game that wants tables writes a manifest and its CSV (`tools/tables/CLAUDE.md`, `docs/guide/config-and-reflection.md`).
- `be_add_game_tables_check(NAME MANIFEST OUT_DIR [CSV_DIR SCHEMA])` in `cmake/BagiEngine.cmake`: a ctest that fails on a hand-edited generated config and, with the CSV folder and the schema, on a config the sheets no longer give. Adapt: call it from the game's CMakeLists when the game has tables.
- The content guard hook refuses a hand edit of a generated config. Adapt: nothing.
