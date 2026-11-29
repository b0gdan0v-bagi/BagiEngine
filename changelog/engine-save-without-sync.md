# Saves: an atomic write and a save can skip the disk sync (WriteDurability::Flushed)

- Version: 0.31.16
- Entry: engine-save-without-sync
- Date: 2026-11-29
- Bump: patch

## Added
- `WriteDurability` (`Synced`, `Flushed`) in `BECore/File/File.h`: `WriteFileAtomically`, `SaveGameService::WriteSlot` and `Save` take it, default `Synced`. `Flushed` writes the temp file, closes and renames it without `File::Sync`: it survives a crash or a kill of the process; after a power loss the file may be old, new or damaged. Adapt: nothing for existing callers; a game that saves often (per move) writes `Flushed` to a slot of its own and keeps a `Synced` copy under another name.
- `FileSyncCount()`: how many `File::Sync` calls the process made (a relaxed atomic), for a test that checks where a game syncs. Adapt: nothing.
