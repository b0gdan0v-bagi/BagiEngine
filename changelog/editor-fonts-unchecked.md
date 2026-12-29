# The editor checks the fonts of a project before it reads them

- Version: 1.93.1
- Entry: editor-fonts-unchecked
- Date: 2026-12-29
- Bump: patch

## Changed
- A font of the project's `assets/fonts/` that takes the place of an editor font (Inter, Inter SemiBold, Lucide, JetBrains Mono) passes `CheckFontData()`. A damaged one gives way to the engine's file of the same name with one warning in the Console, and the editor starts.
- ImGui's own font parser is guarded against files that pass the check and still name glyphs, boxes or line heights it cannot take: a glyph wider or higher than 4 em is not drawn in the editor.
- `asset_import` and the import of the Files panel refuse a damaged font with the reason (`unsupported_asset`); before, four magic bytes were enough.
