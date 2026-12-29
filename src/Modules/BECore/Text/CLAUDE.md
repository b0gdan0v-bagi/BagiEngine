# Text Module Guidelines

## Overview

Text drawn by the engine through `IRenderer`, in both backends and both run modes (ImGui is not involved; it stays the tool UI). The font file is parsed with `stb_truetype` (`src/Modules/stb/`), glyphs are drawn into page textures, and a text is one textured quad per glyph. Nothing here needs a window to be measured or laid out, so layout is tested without a GPU.

```
Font (.ttf/.otf bytes, CPU)  ->  FontChain (the fonts of one text)  ->  TextLayout (pure: lines, glyph positions)  ->  FontAtlas (pages of glyph pictures; GlyphOutline grows them)  ->  TextRenderer (DrawTexture per glyph)
        ^ FontLoader                                                                                                ^ FontAtlasLibrary (one atlas per font and pixel size)
                                                            TextComponent (a scene component that does all of it) 
```

| Class | Role |
|-------|------|
| `Font` (`IResource`) | The bytes of a font file and the parsed `stbtt_fontinfo` (hidden behind `Impl`; the only file with the stb implementation is `Font.cpp`). Metrics, advances, kerning (GPOS pair lookups, else the `kern` table), `RasterizeGlyph()` to a coverage bitmap, or `GetGlyphBox()` (the size without drawing) and `RasterizeGlyphInto()` (into a caller buffer, no heap block): stb_truetype's temporaries come from the thread's scratch arena inside a `StbScratchGuard` around each stb call, and its free is then a no-op because every stb call frees what it made before it returns (outside a guard they go to `AllocRouting` as before). `GetFamilyName()` reads the family from the name table ("PT Sans"; the RmlUi host registers the font under it). `FindGlyph(cp)` is 0 for a missing code point, `ResolveGlyph(cp)` falls back to U+FFFD, then `?`, then `.notdef`. All queries are const and thread safe |
| `FontLoader` (`IResourceLoader`) | `.ttf` / `.otf`. Reads the file and parses it: CPU only, so it may run in `LoadAsync` on a pool thread |
| `Utf8` | `DecodeNext` (a malformed byte gives U+FFFD and consumes one byte, so a loop always ends), `Append`, `CountCodePoints`, `CutToBytes` (a byte limit that splits no character), `CopyToBuffer` (into a fixed buffer, cut that way; false when it already holds the text), `WithoutByteOrderMark`, `Encode` (`Append` into four bytes), `HasControlCharacter` (C0, DEL, C1), `QuotableText` (a client's text before it is quoted: cut, controls as `?`), `AppendOneLine` / `OneLineText` (another program's text shown on one line: controls and line separators as blanks, cut between characters, no trim) |
| `PercentEncode` (`UrlText.h`) | Text for a part of a URL: the RFC 3986 unreserved characters and the caller's `keep` stay |
| `FontChain` | The fonts one text is laid out with, the primary first: a view of at most `kMaxFonts` fonts that owns none, each with a `baselineShift` ("Font chains") |
| `TextLayout::Layout(chain or font, utf8, options)` | Pure. `Layout(..., into)` reuses the capacity of a result; the by-value form is a wrapper. Lines, wrapping, alignment, line spacing, overflow (`Clip`, `Ellipsis`, `AutoFit`) to `PositionedGlyph`s: the font of the chain, its glyph and the pen position on the baseline, relative to the top-left of the text box. Rules are in the header comment |
| `ShelfPacker` | Pure rectangle packer used by the atlas |
| `GlyphOutline::Dilate` | Pure. Two forms with the same bytes: on a `GlyphBitmap`, and into a caller buffer with a `Kernel` (the weights of a radius, in the scratch arena) that the caller builds once for many glyphs. A glyph bitmap grown by a radius of pixels on every side (the max of coverage times a one-pixel soft edge); the picture of an outline contains the fill. The radius is cut to `kMaxOutlinePixels` |
| `FontAtlas` | The glyphs of one font at one whole pixel size, in page textures made by `IRenderer::CreateTexture()` without a mip chain (a glyph is drawn 1:1, or shrunk by less than one raster step under a camera zoom). White glyphs with the coverage in alpha, a 1 px transparent border around each. With `outlinePixels` above 0 the pictures are the dilated glyphs (offsets follow). `Prepare()` adds missing glyphs as **new pages**; a page is never written again, so a frame in flight never reads a page that changes. It measures every missing glyph first (packing needs sizes only) and draws each placed glyph alone, in its own scratch scope, into the page buffer: the heap holds the page buffers, the textures and the glyph table (a node per glyph, kept for the life of the atlas), never a bitmap per glyph |
| `FontAtlasLibrary` (`CoreManager::GetFontAtlasLibrary()`) | One atlas per (font, pixel size, outline pixels), made on first use; a plain one is preloaded with the ranges of `TextConfig.xml`, an outline one is not (its glyphs come on first use: dilating is the costly part). `QuantizeOutline` makes a width whole (0 stays 0, anything above is at least 1). The key is the `Font` **object**, and the resource cache keys a font by the text of its path, so a file spelled another way (`a/./f.ttf`, `a/f.ttf`) is another font with atlases of its own, made once. An atlas lives until `Clear()` or a renderer change (nothing evicts a font in a running app; `ResourceManager::ClearCache()` leaves the old entries in the library), so showing a scene again, also after a scene unload and load, builds nothing (`FontAtlasSceneSwitchTest`); new work on a show is a new size (the view scale of a scene, a resized output), an outline atlas on its first use, or glyphs outside the preload (a page per `Prepare` that finds a missing glyph). Drops everything when the renderer changes (`IRenderer::GetId()`); `Application::Cleanup()` calls `Clear()` before the renderer is destroyed |
| `TextFonts` | The loaded fonts of one text: the files of a `FontChainPaths` kept alive with the `FontChain` over them, and the atlases of the fonts a layout used. A fallback that does not load is logged and left out; without its primary the chain is empty and the text is not drawn |
| `TextCoverage` | What the fonts of a `TextSettings` cannot draw: the chain of every face of every family and of the default font, loaded once per check. `FindShapingScript()` beside it names the scripts that need shaping ("The string table check") |
| `TextSettings` | `config/TextConfig.xml`; its elements and attributes and the rules of `ResolveFontPath()` and `ResolveFontChain()` are in `TextSettings.h`. The default `preload` ranges are Basic Latin, Latin-1, Cyrillic and the general punctuation (a range is cut at U+10FFFF with an error, one that starts past it is dropped); the file is a document for `doc_*` (`TextConfigShape`, a shape with a check that refuses what the reader would skip) |
| `TextRenderer::Draw` | Prepares the glyphs, then draws one quad each at a whole output pixel. For a chain it takes `TextAtlases` (fill and outline atlas per font of the chain); the single-atlas forms draw a one-font layout. With `TextEffects` (outline colour and width, hard shadow colour and offset, all in pixels of the layout, which `Draw` stretches, so output pixels without a camera zoom; paint, never layout) the whole layout is drawn in three passes: shadow (the outline pictures when there is an outline), outline, fill, so neighbours never paint over each other's effects. The caller passes the outline atlas of `QuantizeOutline(width)`; clipping stays the caller's |
| `TextLayoutCache` | Keeps the last layout of one text and makes a new one only when the font chain, the text or an option changed (its result keeps its capacity across texts); `TextComponent` and the UI's `UITextPainter` each hold one |
| `TextComponent` | A scene component: text in the upright rect of the node's box (`Scene/NodeBox.h`): a scale sizes the rect and not the letters, a turn is not followed, a box scaled to nothing shows no text |
| `UITextComponent` (`UI/CLAUDE.md`) | The same path in a UI canvas: the effective size is the UI size times the canvas scale, with a vertical alignment of its own |

## Font chains

- Each code point takes its glyph from the first font of the chain that has it; one that no font has is the placeholder of the primary. A visible ASCII character whose glyph has no advance counts as not had: an icon font maps the letters of its ligature names to such blanks (Lucide), which would draw as nothing instead of falling back. Spaces and tabs are always the primary's, and an ellipsis is three dots only when no font has U+2026.
- Line metrics (ascent, descent, line height) are the primary's alone, so a line does not change height with its content. Every glyph stands on the line's baseline; `baselineShift` (em, positive is down) moves a fallback font's glyphs off it, and the primary's is ignored.
- Kerning is applied only between two glyphs of the same font: a glyph index means nothing to another font.
- A `const Font&` form of the layout or the cache is a chain of that one font.
- `TextComponent`, `UITextPainter` and the caret stops of `UITextFieldComponent` use the chain of the request (`TextFonts`); the line height of a field is the primary's. The profiler overlay, the font inspector and the RmlUi host use one font.
- **Shaping seam:** `BuildItems` (`TextLayout.cpp`) is the one place where code points become (font, glyph, advance), one for one; shaping would replace it, and with it the caret stops of `UITextFieldComponent::MeasureLine`, which repeat its advances.

## The string table check

`content_validate` and `doc_save` of `config:UIStrings` (`UIStringsShape`) and the String Table panel's Save refuse a text that cannot be drawn (`UI/UIStringGlyphs.h`), with the fonts of the running `FontAtlasLibrary`:

- a script that needs shaping or right-to-left order, even when a font has its letters: they would draw unjoined and backwards;
- a character that the chain of **any** face of any family, or of the default font, lacks, because a table does not say which style draws a key. A family of an app therefore needs a `fallback` for what its own face lacks. A font a text names by `fontPath` is not checked.

## Sizes and pixels

- A font size is the **em square in pixels** (CSS `font-size`), not the ascent plus descent. At 16 the line is a little taller than 16 (`Font::GetVerticalMetrics(16).LineHeight()`).
- A text is laid out and rasterized in **output pixels**. `TextComponent` takes its size in scene units, multiplies by the scale of `IRenderer::GetViewTransform()` and rounds to a whole pixel (`FontAtlasLibrary::QuantizeSize`): a scene that is fitted to a bigger output gets sharp text, not a stretched picture. `TextRenderer::Draw()` converts back to the units of the view and snaps each glyph to a whole output pixel, so the atlas picture is drawn 1:1.
- **Under a camera zoom** (`Scene/CLAUDE.md`, "2D camera") `TextComponent` and `UITextPainter` use `ViewTransform::RasterScale()` instead: the fit times the zoom rounded up to a fixed step, so a smoothly zooming camera makes atlases (and layouts) for the steps only. `Draw()` shrinks the glyphs to the view's scale and then snaps the origin of the text alone (corners rounded one by one shake the baseline). Two texts stay at the view's resting scale, a size per zoom value: a `literal` one (the typed line of a text field, whose caret the field places by its own measure) and any text of a painter that `Measure()` was asked (a tooltip sizes its plate from the answer; another size could wrap differently).
- **A show / hide transition** (`ViewTransform::restingScale`) stretches the quads of a UI text and makes no size of its own: atlases, layouts and measures stay those of the resting draw, so an enlarging transition is slightly soft while it runs.
- The UI canvases (`UITextComponent`, the UI plan in the local plan store) use the same path: the effective size is the UI size times the canvas scale times the pixel density, and a canvas sets its own view transform around its draw.
- An outline width is in pixels of the layout too and whole (`QuantizeOutline`); the outline atlas is keyed by it, so every width is an atlas of its own.
- `AutoFit` steps in whole pixels, which also keeps the number of atlases small. One atlas costs about 40 ms the first time (the preload), then nothing.

## Using text in a scene

```xml
<node name="Score"><components>
  <component type="TransformComponent" x="20" y="20"/>
  <component type="RectComponent" width="300" height="48"/>
  <component type="TextComponent" text="Score: 0" fontSize="32" align="Left" overflow="Ellipsis" wrap="false">
    <color r="255" g="255" b="255" a="255"/>
  </component>
</components></node>
```

Outline and hard shadow: `_outlineWidth` + `_outlineColor` and `_shadowOffsetX/Y` + `_shadowColor`, in scene units (times the view scale, like the size). The width is rounded to whole pixels of the layout for the outline atlas and the offsets are rounded, so a shadow lands on a pixel. They are paint: the layout and its cache never see them, and a `Clip` box cuts them with the text. A `UITextComponent` has the same through `textOutline="width,color"` and `textShadow="offsetX,offsetY,color"` (`UITextEffects`), faded with the text of a disabled control.

A width or height of 0 means no limit. `fontPath` empty is the face of `fontFamily` (empty: the default family) at `fontWeight` (400 or 700, the nearest face of the table); a path wins over both. A changed path, family or weight is loaded by the next draw. A family that the table does not know is logged once per change and the default font is used; `content_validate` reports it as a `Reference` error on `drawer(fontFamily)` fields (`UITextComponent`, `UITextFieldComponent`, `TextComponent`). Change the text at run time with `SetText()` (or write `_text`; the next draw lays it out again). `overflow="Clip"` clips the drawing to the box when the text does not fit; the clip is pushed and popped around the glyphs.

## Rules

- **Main thread for the GPU.** `FontAtlas` and `FontAtlasLibrary` make textures; never call them from `LoadAsync` or a pool thread. `Font` and `TextLayout` have no such limit.
- **A font file is input nobody trusts.** `stb_truetype` checks no offset of the file, so `CheckFontData()` (`FontCheck*`) judges the bytes before the parser sees them. A new `stbtt_` call, or a new table read, extends the check, its tests and the fuzz target `FontFile` in the same change. A refused font is Failed and the chain's next one draws. The editor's ImGui fonts pass the same check, and a refused file of a project gives way to the engine's (`src/Widgets/ImGuiFonts.h`). ImGui reads them with its own copy of the parser, held by `src/Widgets/ImGuiStbTrueType.h` to what `Font.cpp` does for this one. A new `stbtt_` call of either copy extends that copy's guards.
- **No GPU object outlives its renderer.** Hold glyph pages only through `FontAtlas` / the library. Anything that caches atlases itself must clear them before the renderer is destroyed (`IRenderer::WaitIdle()` first, then free).
- Code points that no font of the chain has are drawn with the placeholder of the primary; do not substitute strings in app code.
- **An icon inside a text** is its code point in the string, `&#xE038;` in XML and in `.ui.html`; `src/Widgets/Icons/IconsLucide.h` lists them.
- **One choice of the face:** `FontAtlasLibrary::ResolveFontPath(FontRequest)` (path, else family and weight) and `ResolveFontChain` over it, used by `UITextComponent` and `TextComponent`; the layout check of a UI text measures through the same fonts it draws with.
- The default font is `assets/fonts/PT_Sans-Web-Regular.ttf` (ParaType, SIL Open Font License 1.1, license text next to it; the name "PT Sans" is a reserved font name, so ship it unmodified). It covers Basic Latin, Latin-1, Cyrillic including Ё and the general punctuation, which `tests/BECore/FontTest.cpp` checks. `TextConfig.xml` registers the families: PT Sans at 400 and 700 (`PT_Sans-Web-Bold.ttf`, the same OFL text `PT_Sans-OFL.txt`, unmodified) and Russo One at 400 (`RussoOne-Regular.ttf`, SIL OFL 1.1 in `RussoOne-OFL.txt`, a display face with Latin and Cyrillic; "Russo" is a reserved name, so unmodified too); any other weight takes the nearest face, so Russo One has bold only as its one face. Bold is a face, not a style: a width that fits at 400 may not fit at 700, and the validator measures with the chosen face. The web page grows by about 0.5 MB (`assets/` is packed whole). An app adds its own font to its `assets/` and sets `fontPath`, or replaces `TextConfig.xml` (an app's file replaces the engine's whole file).
- The family `Lucide` (`assets/fonts/lucide.ttf`, the icon font) and the root `fallback="PT Sans, Lucide"` give every text Cyrillic and icons; an app with its own `TextConfig.xml` repeats both to keep them. A text's own font is asked first: the faces of the shipped families have nothing on the private use code points of the icons, Inter and JetBrains Mono do, so a `fontPath` naming one of them draws its own glyphs there.
- The engine ships an `assets/` directory now (`assets/fonts/`); `FileSystem` mounts it as the lowest layer of `assets`, and an app's file of the same relative path replaces it.

## Not done

Text shaping, ligatures, right-to-left and complex scripts (the string table check refuses them; CJK passes once a font of each chain has it), italic and synthetic bold (a weight is a face of its own file; a missing weight takes the nearest face), rich text, vertical alignment inside the box, shadow blur, RmlUi text in another face or with fallback fonts (its host loads the default face only), signed distance fields, color glyphs and emoji. A glyph that is larger than a page (very large sizes) is skipped with a log line.

## Tests

`tests/BECore/`: `Utf8Test`, `FontTest` (loads the shipped font, checks its coverage), `TextLayoutTest` (wrapping, alignment, ellipsis, auto-fit, Cyrillic), `ShelfPackerTest`, `FontAtlasTest` (pages, padding, never rewriting a page, the library), `FontAtlasScratchTest` (every picture is what `Font` and `GlyphOutline` give; the heap blocks of a preload), `TextRendererTest` (the draw and its effects), `UITextZoomTest` (the UI text under a camera zoom), `TextSettingsTest`, `TextFontsTest`, `TextConfigDocumentTest`, `TextComponentTest` (a scene from XML into a `RecordingRenderer`), `UIStringGlyphsTest` (the string table check). The pixels on screen were checked on the SDL backend with a headless run and a screenshot; the Vulkan backend ran the same scene without errors but its picture was not looked at (no capture on Vulkan).
