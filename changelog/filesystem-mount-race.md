# Folders can be mounted while worker threads look files up

- Version: 1.89.12
- Entry: filesystem-mount-race
- Date: 2026-12-28
- Bump: patch

## Changed
- File system: `Mount()`, `Unmount()` and the lookups (`ResolvePath()`, `Exists()`, `EnumerateFiles()` and the others) may run on any thread at once. Before, setting the save folder while assets were loading could read a table that was being changed. Content roots, the overlay and the project folder are still set before `Initialize()`.
