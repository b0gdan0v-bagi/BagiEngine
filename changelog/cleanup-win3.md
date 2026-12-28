# Editor panels: shared code instead of copies

- Version: 1.89.20
- Entry: cleanup-win3
- Date: 2026-12-28
- Bump: patch

## Added
- `SpriteEntry::GetAtlasGroup()`, `EnumUtils<E>::CastIgnoreCase()`, `WaitForRenderer()` and `ReferencePathVisitor`, the base of a visitor that looks for references.

## Changed
- A client's long unknown `kind` comes back cut in the refusal of an asset listing.
- The model and 2D skeleton windows share one clip list and playback, and the viewport's window is split into its steps. The panels work as before.
