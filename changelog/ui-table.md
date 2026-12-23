# UI table with columns

- Version: 1.14.0
- Entry: ui-table
- Date: 2026-12-23
- Bump: minor

## Added
- `UITable` and `UITableColumnComponent`: a table with a sticky header row over virtual rows, both in shared columns. A drag of a header edge resizes a column, a click on a header cell asks for a sort (`sortBind`, `sortAction`), and `selectionBind` marks the chosen row.
- `data-widget="table"` makes the same table from HTML and CSS.
- `ui_tree` shows the columns of a table and the column of each cell.
