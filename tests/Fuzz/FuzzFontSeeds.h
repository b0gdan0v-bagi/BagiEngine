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

    /// A `cmap` table of one format 12 subtable
    [[nodiscard]] FuzzBytes MakeGroupCharacterMap(const Vector<FontSeedSegment>& groups);

    /// The parts of a small `CFF ` table
    struct CffSeed {
        Vector<FuzzBytes> charstrings;  // of each glyph
        Vector<FuzzBytes> localSubrs;
        Vector<FuzzBytes> globalSubrs;
        /// When not empty the font is a CID font of one font dictionary, which holds the local subroutines, and this is its FDSelect (format 0)
        Vector<uint8_t> glyphDicts;
    };

    [[nodiscard]] FuzzBytes MakeCffTable(const CffSeed& seed);

    /// Appends a number that a charstring pushes
    void AppendCharstringNumber(FuzzBytes& code, int16_t value);

    /// A charstring of @p numbers and then the operator @p op
    [[nodiscard]] FuzzBytes MakeCharstring(const Vector<int16_t>& numbers, uint8_t op);

    /// Glyphs as those of MakeFontSeed(): a square, a triangle that a local subroutine draws, an empty one, and one that a global subroutine draws
    [[nodiscard]] CffSeed MakeCffGlyphs();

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
     * @brief The tables of a small valid TrueType or OpenType font, each a blob that a test changes before Build()
     *
     * Short `loca` offsets, 1000 units per em. An empty table is left out of the file.
     */
    struct FontSeed {
        FuzzBytes cff;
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

        /// Puts the outlines of @p glyphs in `cff`, in place of `glyf` and `loca`, and writes their number as SetGlyphs() does
        void SetCffGlyphs(const CffSeed& glyphs);

        /// The font file
        [[nodiscard]] FuzzBytes Build() const;

        /// The same font as the only one of a collection
        [[nodiscard]] FuzzBytes BuildCollection() const;
    };

    /// Glyphs: 0 a square (.notdef), 1 a triangle ('A'), 2 empty (the space), 3 a composite of two triangles ('B')
    [[nodiscard]] FontSeed MakeFontSeed();

}  // namespace BECore::Fuzz
