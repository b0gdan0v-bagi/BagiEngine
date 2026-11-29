# File: Flush hands the bytes to the OS, the new Sync puts them on the disk

- Version: 0.31.15
- Entry: engine-file-flush-fsync
- Date: 2026-11-29
- Bump: patch

## Added
- `File::Sync()` and `TextFileWriter::Sync()`: flush, then wait for the OS to put the file on the disk (on Apple `F_FULLFSYNC`), for what must survive a power loss; milliseconds, seconds on a busy disk. Adapt: a game that needs a durable write of its own file calls `Sync` where it called `Flush` for that reason.

## Changed
- `File::Flush()` (and `TextFileWriter::Flush`) only hands the written bytes to the OS: other readers see them and they survive a crash or a kill, not a power loss; it no longer syncs the disk (it was `SDL_FlushIO`, a full sync on Apple, which made a per-line flush stall on a busy disk). The atomic write of `WriteFileAtomically` (and so the saves) now syncs its temp file before the rename. Adapt: nothing for a log flushed per line; a caller that relied on `Flush` for durability calls `Sync`.
