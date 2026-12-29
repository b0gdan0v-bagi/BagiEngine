# The config editor keeps linked values and their context in step

- Version: 1.95.3
- Entry: config-editor-linked-fields
- Date: 2026-12-29
- Bump: patch

## Changed
- `doc_put` of `context` or `formulas` that a value of the document (`from`, `expr`) no longer fits is refused with `invalid_params` and the name of the value. Before, it was taken, every undo step was then dropped and a save wrote a config that did not open. To rename a level: put the new name beside the old one, move the values, take the old one away.
- `doc_put` and `doc_list_insert` with `value` take fields that hold a `from` or an `expr`; what `doc_snapshot` gave can be put back.
