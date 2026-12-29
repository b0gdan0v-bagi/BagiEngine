# The macOS file watch walks folders on a queue of its own, the engine builds on Linux again

- Version: 1.101.0
- Entry: win-review-mac-leftovers-2
- Date: 2026-12-29
- Bump: minor

## Added
- `Utf8::CopyToBuffer()` (`BECore/Text/Utf8.h`): copies a text into a fixed buffer and cuts it at a whole character.

## Changed
- macOS: a large folder moved into a watched one no longer holds up adding or removing a watch. After `RemoveDirectory()` no file of that directory is reported.
- The last lines of the log of a start that failed reach `engine.log`.
- `BECoreModule` and the room server compile with libstdc++ (Linux) again.
- `Widgets/TextBuffer.h` is removed: `CopyTextToBuffer()` is `Utf8::CopyToBuffer()`.
