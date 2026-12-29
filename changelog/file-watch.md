# The file watch reports a folder moved into the content with its files

- Version: 1.92.16
- Entry: file-watch
- Date: 2026-12-29
- Bump: patch

## Changed
- Windows and macOS: a folder with files moved, renamed or unpacked into watched content is reported file by file, as on Linux, so new configs, materials, shaders and models in it are hot-loaded without a rescan or a restart.
- Linux: after a burst that overflowed the kernel's queue, folders made during it are watched too.
- macOS: lost events reported for a folder above the watched one are no longer ignored.
- Windows: adding a watch no longer waits while a big folder is walked.
