# A save that could not be read back does not replace a good one

- Version: 1.92.17
- Entry: save-replaces-good-save
- Date: 2026-12-29
- Bump: patch

## Changed
- `SaveGameService::Save()` answers `SaveErrorKind::WriteFailed` for a state past a limit of the reader (a list over 65536 elements, too deep a nesting, a name over 4096 bytes), and the save written before stays. Before, it wrote a file that no load could read.
