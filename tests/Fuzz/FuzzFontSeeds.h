#pragma once

#include <BECore/Types/Types.h>
#include <Fuzz/FuzzMutator.h>

namespace BECore::Fuzz {

    /// A point of a contour, in font units
    struct FontSeedPoint {
        int16_t x = 0;
        int16_t y = 0;
        bool onCurve = true;
    };

    /// A glyph placed in a composite, moved by (dx, dy)
    struct FontSeedComponent {
        uint16_t glyph = 0;
        int16_t dx = 0;
        int16_t dy = 0;
    };

    /// The codes first..last that map to the glyphs from `glyph` on
    struct FontSeedSegment {
        uint16_t first = 0;
        uint16_t last = 0;
        uint16_t glyph = 0;
    };

    /// The bytes of a simple glyph of `glyf`
    [[nodiscard]] FuzzBytes MakeSimpleGlyph(const Vector<Vector<FontSeedPoint>>& contours);

    /// The bytes of a composite glyph of `glyf`
    [[nodiscard]] FuzzBytes MakeCompositeGlyph(const Vector<FontSeedComponent>& parts);

    /// A `cmap` table of one format 4 subtable; the closing segment of U+FFFF is added
    [[nodiscard]] FuzzBytes MakeSegmentCharacterMap(const Vector<FontSeedSegment>& segments);

    /// A `kern` table of one pair of glyphs
    [[nodiscard]] FuzzBytes MakeKernTable(uint16_t left, uint16_t right, int16_t value);

    /// A `GPOS` table that moves one pair of glyphs, as a set of pairs (format 1)
    [[nodiscard]] FuzzBytes MakePairPositioningTable(uint16_t left, uint16_t right, int16_t value);

    /// A `GPOS` table that moves one pair of glyphs, through classes of glyphs (format 2)
    [[nodiscard]] FuzzBytes MakeClassPositioningTable(uint16_t left, uint16_t right, int16_t value);

    /// A `name` table of the family name in ASCII, as the Windows entry
    [[nodiscard]] FuzzBytes MakeNameTable(StringView family);

    /// Writes a big-endian number over the bytes at @p offset
    void PutFontU16(FuzzBytes& bytes, size_t offset, uint16_t value);
    void PutFontU32(FuzzBytes& bytes, size_t offset, uint32_t value);

    /**
     * @brief The tables of a small valid TrueType font, each a blob that a test changes before Build()
     *
     * Short `loca` offsets, 1000 units per em. An empty table is left out of the file.
     */
    struct FontSeed {
        FuzzBytes cmap;
        FuzzBytes glyf;
        FuzzBytes gpos;
        FuzzBytes head;
        FuzzBytes hhea;
        FuzzBytes hmtx;
        FuzzBytes kern;
        FuzzBytes loca;
        FuzzBytes maxp;
        FuzzBytes name;

        /// Makes `glyf`, `loca` and `hmtx` of @p glyphs and writes their number into `maxp` and `hhea`
        void SetGlyphs(const Vector<FuzzBytes>& glyphs);

        /// The font file
        [[nodiscard]] FuzzBytes Build() const;

        /// The same font as the only one of a collection
        [[nodiscard]] FuzzBytes BuildCollection() const;
    };

    /// Glyphs: 0 a square (.notdef), 1 a triangle ('A'), 2 empty (the space), 3 a composite of two triangles ('B')
    [[nodiscard]] FontSeed MakeFontSeed();

}  // namespace BECore::Fuzz
