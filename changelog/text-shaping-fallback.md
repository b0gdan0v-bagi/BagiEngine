# Text: fallback fonts, and a string table check of what the fonts can draw

- Version: 1.33.0
- Entry: text-shaping-fallback
- Date: 2026-12-24
- Bump: minor

## Added
- A character the font of a text lacks comes from a fallback font: `fallback` in `config/TextConfig.xml`, for every text or for one family. The engine's file names PT Sans and the Lucide icons, so an icon can stand inside any text. An app with its own `TextConfig.xml` repeats the `fallback` attribute and the `Lucide` family to get the same.
- `FontChain`, with overloads of `TextLayout::Layout()`, `TextLayoutCache::Get()` and `TextRenderer::Draw()` that take several fonts.

## Changed
- The check of a string table reports a string that needs shaping (Arabic, Hebrew, Thai, Devanagari) or has a character that the fonts of some family cannot draw. It is an error, so the editor does not save such a table; a running app still reads it.
