#pragma once

#include <BECore/Assert/AssertMacros.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace BECore::FontCheckDetail {

    // What one glyph may be built of. The parser holds all of it in memory and cuts each curve by its size in pixels, so a few KB of a file would else cost seconds to draw
    inline constexpr uint32_t kMaxGlyphVertices = 1 << 14;

    /// The answer of a check that does not accept the file; @p reason is a sentence with static storage
    [[nodiscard]] inline std::unexpected<StringView> Refuse(const char* reason) {
        return std::unexpected<StringView>(reason);
    }

    /// The big-endian numbers of a font file. A read must be of bytes that Fits() has accepted: the check of the file is that every read is.
    class FontBytes {
    public:
        explicit FontBytes(Span<const uint8_t> data) : _data(data) {}

        [[nodiscard]] size_t Size() const {
            return _data.size();
        }
        [[nodiscard]] bool Fits(size_t offset, size_t length) const {
            return offset <= _data.size() && length <= _data.size() - offset;
        }
        /// The bytes of one table, which its reads are then relative to and bounded by
        [[nodiscard]] FontBytes Slice(size_t offset, size_t length) const {
            ASSERT(Fits(offset, length), "a font table past the file");
            return FontBytes(_data.subspan(offset, length));
        }

        [[nodiscard]] uint8_t U8(size_t offset) const {
            ASSERT(Fits(offset, sizeof(uint8_t)), "a font read past the file");
            return _data[offset];
        }
        [[nodiscard]] uint16_t U16(size_t offset) const {
            return static_cast<uint16_t>((U8(offset) << 8) | U8(offset + 1));
        }
        [[nodiscard]] int16_t S16(size_t offset) const {
            return static_cast<int16_t>(U16(offset));
        }
        [[nodiscard]] uint32_t U32(size_t offset) const {
            return (static_cast<uint32_t>(U16(offset)) << 16) | U16(offset + 2);
        }

    private:
        Span<const uint8_t> _data;
    };

    /// Where a table lies in the file
    struct FontTable {
        size_t offset = 0;
        size_t length = 0;
    };

    /// A byte of a sound font that the parser would go wrong by, and what it has to be
    struct FontPatch {
        size_t offset = 0;
        uint8_t value = 0;
    };

    /**
     * @brief The TrueType outlines: every `loca` entry inside `glyf`, every glyph inside its own range, composites without a cycle and of bounded cost,
     * no glyph of more than kMaxGlyphVertices, no glyph or part of one larger than kMaxGlyphEms, and a bounded number of points in the whole font.
     *
     * Both tables lie inside the file and @p glyphCount is that of `maxp`. The bytes the file has to be changed at are added to @p patches.
     */
    [[nodiscard]] std::expected<void, StringView> CheckTrueTypeOutlines(const FontBytes& bytes, FontTable loca, FontTable glyf, uint32_t glyphCount, uint32_t unitsPerEm, bool longOffsets,
                                                                        Vector<FontPatch>& patches);

    /**
     * @brief The CFF outlines: every structure the parser reads inside the table, and every charstring run as it would be, within a budget.
     *
     * @p table is the bytes of `CFF ` alone and @p glyphCount is that of `maxp`.
     */
    [[nodiscard]] std::expected<void, StringView> CheckCffOutlines(const FontBytes& table, uint32_t glyphCount);

    // Whether every read of the parser in an optional table, @p table being its own bytes, stays inside it
    [[nodiscard]] bool IsKerningReadable(const FontBytes& table);
    /// Also bounds the lookups and subtables the parser walks for one pair of glyphs
    [[nodiscard]] bool IsPositioningReadable(const FontBytes& table);
    [[nodiscard]] bool IsNameReadable(const FontBytes& table);

}  // namespace BECore::FontCheckDetail
