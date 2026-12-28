# Saves and restores no longer damage a file

- Version: 1.90.3
- Entry: atomic-save
- Date: 2026-12-28
- Bump: patch

## Added
- `BinarySerializer::GetLimitError()`: why a reader would refuse the stream.

## Changed
- The cook fails on a `.xml` that does not parse, a scene config and a node file too. Before, it copied the broken file and reported success. An app with such a file in `config/` sees its cook fail until the file is repaired.
- `BinarySerializer::SaveToFile` writes nothing when a reader would refuse the stream (a list over 65536 elements, nesting over 128, a too long `PoolString`).
- `XmlSerializer::SaveToFile` writes atomically: a failed write keeps the old file.
- The restore points read a copy whole before they trust it, so a damaged copy of the right size is written again.
- A migration run marks a `--backup` folder inside the project, and later runs leave it alone. A backup folder inside `config`, or one that holds other files, is refused.
- Undo of "Apply to prefab" keeps a node file that is a symbolic link.
