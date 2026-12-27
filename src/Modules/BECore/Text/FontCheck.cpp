#include "FontCheck.h"

#include <BECore/Text/FontCheckInternal.h>
#include <bit>

namespace BECore {

    namespace {

        using FontCheckDetail::FontBytes;
        using FontCheckDetail::FontPatch;
        using FontCheckDetail::FontTable;
        using FontCheckDetail::Refuse;

        // The container
        constexpr size_t kOffsetTableSize = 12;
        constexpr size_t kTableRecordSize = 16;
        constexpr size_t kTagSize = 4;
        constexpr size_t kCollectionHeaderSize = 16;
        constexpr uint32_t kCollectionVersion1 = 0x00010000;
        constexpr uint32_t kCollectionVersion2 = 0x00020000;

        // The metrics tables, up to the last field that is read
        constexpr size_t kHeadSize = 54;
        constexpr size_t kHeadUnitsPerEm = 18;
        constexpr size_t kHeadLocaFormat = 50;
        constexpr uint16_t kMinUnitsPerEm = 16;
        constexpr uint16_t kMaxUnitsPerEm = 16384;
        constexpr size_t kMaxpSize = 6;
        constexpr size_t kMaxpGlyphCount = 4;
        constexpr size_t kHheaSize = 36;
        constexpr size_t kHheaMetricCount = 34;
        constexpr size_t kLongMetricSize = 4;
        constexpr size_t kBearingSize = 2;

        // The character map
        constexpr size_t kCmapHeaderSize = 4;
        constexpr size_t kEncodingRecordSize = 8;
        constexpr uint16_t kPlatformUnicode = 0;
        constexpr uint16_t kPlatformMicrosoft = 3;
        constexpr uint16_t kMicrosoftUnicodeBmp = 1;
        constexpr uint16_t kMicrosoftUnicodeFull = 10;
        constexpr size_t kByteMapHeaderSize = 6;
        constexpr size_t kTrimmedMapHeaderSize = 10;
        constexpr size_t kSegmentMapHeaderSize = 16;  // with the pad between the end codes and the start codes
        constexpr size_t kSegmentMapSearchRange = 8;
        constexpr size_t kGroupMapHeaderSize = 16;
        constexpr size_t kGroupSize = 12;

        /// The table directory of one font of the file
        class Directory {
        public:
            Directory(const FontBytes& bytes, size_t fontStart, uint32_t count) : _bytes(bytes), _fontStart(fontStart), _count(count) {}

            /// The record the parser takes: the first of the tag, and none when its offset is 0
            [[nodiscard]] Optional<FontTable> Find(StringView tag) const {
                for (uint32_t i = 0; i < _count; ++i) {
                    const size_t record = _fontStart + kOffsetTableSize + i * kTableRecordSize;
                    if (!TagIs(record, tag)) {
                        continue;
                    }
                    const FontTable table{_bytes.U32(record + 8), _bytes.U32(record + 12)};
                    return table.offset != 0 ? Optional<FontTable>(table) : std::nullopt;
                }
                return std::nullopt;
            }

            /// The table of @p tag when it lies inside the file
            [[nodiscard]] Optional<FontTable> FindInside(StringView tag) const {
                const Optional<FontTable> table = Find(tag);
                return table && _bytes.Fits(table->offset, table->length) ? table : std::nullopt;
            }

        private:
            [[nodiscard]] bool TagIs(size_t offset, StringView tag) const {
                for (size_t i = 0; i < kTagSize; ++i) {
                    if (_bytes.U8(offset + i) != static_cast<uint8_t>(tag[i])) {
                        return false;
                    }
                }
                return true;
            }

            const FontBytes& _bytes;
            size_t _fontStart;
            uint32_t _count;
        };

        /// The start of the first font of the file, the only one that is loaded
        std::expected<size_t, StringView> FindFontStart(const FontBytes& bytes) {
            const uint32_t tag = bytes.U32(0);
            // The sfnt versions the parser knows: TrueType 1.0, Apple's 'true' and 'typ1', OpenType 'OTTO', and '1' followed by zeros
            if (tag == 0x00010000 || tag == 0x74727565 || tag == 0x74797031 || tag == 0x4F54544F || tag == 0x31000000) {
                return size_t{0};
            }
            if (tag != 0x74746366) {  // 'ttcf'
                return Refuse("not a TrueType or OpenType file");
            }
            if (!bytes.Fits(0, kCollectionHeaderSize)) {
                return Refuse("the collection header is cut");
            }
            const uint32_t version = bytes.U32(4);
            const auto fontCount = static_cast<int32_t>(bytes.U32(8));
            if ((version != kCollectionVersion1 && version != kCollectionVersion2) || fontCount <= 0) {
                return Refuse("the collection header names no font");
            }
            return size_t{bytes.U32(12)};
        }

        /// Asks for @p value at @p offset where the file says otherwise
        void Want16(const FontBytes& bytes, size_t offset, uint16_t value, Vector<FontPatch>& patches) {
            if (bytes.U16(offset) != value) {
                patches.push_back({offset, static_cast<uint8_t>(value >> 8)});
                patches.push_back({offset + 1, static_cast<uint8_t>(value & 0xFF)});
            }
        }

        /// The segments of a format 4 subtable of @p length bytes at @p start
        std::expected<void, StringView> CheckSegmentMap(const FontBytes& bytes, size_t start, size_t length, Vector<FontPatch>& patches) {
            if (length < kSegmentMapHeaderSize) {
                return Refuse("the character map is cut");
            }
            const uint32_t segmentCount = bytes.U16(start + 6) / 2;
            // The four arrays of one 16 bit number for each segment
            if (segmentCount == 0 || kSegmentMapHeaderSize + size_t{8} * segmentCount > length) {
                return Refuse("the segments of the character map do not fit in it");
            }
            const size_t endCodes = start + 14;
            const size_t startCodes = endCodes + size_t{2} * segmentCount + 2;
            const size_t rangeOffsets = startCodes + size_t{4} * segmentCount;
            for (uint32_t i = 0; i < segmentCount; ++i) {
                const uint16_t first = bytes.U16(startCodes + size_t{2} * i);
                const uint16_t last = bytes.U16(endCodes + size_t{2} * i);
                const size_t rangeOffsetAt = rangeOffsets + size_t{2} * i;
                const uint16_t rangeOffset = bytes.U16(rangeOffsetAt);
                if (rangeOffset == 0 || first > last) {
                    continue;
                }
                // The glyph of the last code of the segment, which the range offset addresses from its own place
                const size_t end = (rangeOffsetAt - start) + rangeOffset + size_t{2} * (last - first) + 2;
                if (end > length) {
                    return Refuse("a segment of the character map points outside it");
                }
            }

            // The search fields the segment count implies, which the parser's binary search walks by
            const uint32_t power = std::bit_floor(segmentCount);
            Want16(bytes, start + kSegmentMapSearchRange, static_cast<uint16_t>(2 * power), patches);
            Want16(bytes, start + kSegmentMapSearchRange + 2, static_cast<uint16_t>(std::bit_width(power) - 1), patches);
            Want16(bytes, start + kSegmentMapSearchRange + 4, static_cast<uint16_t>(2 * (segmentCount - power)), patches);
            return {};
        }

        /// The subtable the parser picks: the last Unicode one of the table's records
        std::expected<void, StringView> CheckCharacterMap(const FontBytes& bytes, FontTable cmap, Vector<FontPatch>& patches) {
            if (cmap.length < kCmapHeaderSize) {
                return Refuse("the character map is cut");
            }
            const size_t recordCount = bytes.U16(cmap.offset + 2);
            if (kCmapHeaderSize + recordCount * kEncodingRecordSize > cmap.length) {
                return Refuse("the records of the character map do not fit in it");
            }
            Optional<uint32_t> chosen;
            for (size_t i = 0; i < recordCount; ++i) {
                const size_t record = cmap.offset + kCmapHeaderSize + i * kEncodingRecordSize;
                const uint16_t platform = bytes.U16(record);
                const uint16_t encoding = bytes.U16(record + 2);
                if (platform == kPlatformUnicode || (platform == kPlatformMicrosoft && (encoding == kMicrosoftUnicodeBmp || encoding == kMicrosoftUnicodeFull))) {
                    chosen = bytes.U32(record + 4);
                }
            }
            if (!chosen || *chosen >= cmap.length || cmap.length - *chosen < sizeof(uint16_t)) {
                return Refuse("there is no Unicode character map");
            }

            // The subtable is bounded by the table and not by its own length field, which real fonts get wrong
            const size_t start = cmap.offset + *chosen;
            const size_t length = cmap.length - *chosen;
            switch (bytes.U16(start)) {
                case 0:
                    // Its length field also says how many codes it maps
                    if (length < kByteMapHeaderSize || bytes.U16(start + 2) > length) {
                        return Refuse("the byte character map does not fit");
                    }
                    return {};
                case 4:
                    return CheckSegmentMap(bytes, start, length, patches);
                case 6:
                    if (length < kTrimmedMapHeaderSize || kTrimmedMapHeaderSize + size_t{2} * bytes.U16(start + 8) > length) {
                        return Refuse("the trimmed character map does not fit");
                    }
                    return {};
                case 12:
                case 13:
                    if (length < kGroupMapHeaderSize || bytes.U32(start + 12) > (length - kGroupMapHeaderSize) / kGroupSize) {
                        return Refuse("the groups of the character map do not fit in it");
                    }
                    return {};
                default:
                    return Refuse("the format of the character map is not supported");
            }
        }

        [[nodiscard]] bool IsReadable(const FontBytes& bytes, const Directory& directory, StringView tag, bool (*check)(const FontBytes&)) {
            const auto table = directory.FindInside(tag);
            return table && check(bytes.Slice(table->offset, table->length));
        }

        /// The whole check of bytes that are not changed; @p patches gets what still has to be rewritten
        std::expected<FontOptionalTables, StringView> Validate(const FontBytes& bytes, Vector<FontPatch>& patches) {
            // The parser keeps its offsets in an int
            if (bytes.Size() < kOffsetTableSize || bytes.Size() > static_cast<size_t>(std::numeric_limits<int32_t>::max())) {
                return Refuse("the file is too short or too large");
            }
            const auto fontStart = FindFontStart(bytes);
            if (!fontStart) {
                return std::unexpected(fontStart.error());
            }
            if (!bytes.Fits(*fontStart, kOffsetTableSize)) {
                return Refuse("the font starts outside the file");
            }
            const uint32_t tableCount = bytes.U16(*fontStart + 4);
            if (!bytes.Fits(*fontStart + kOffsetTableSize, tableCount * kTableRecordSize)) {
                return Refuse("the table directory is cut");
            }
            const Directory directory(bytes, *fontStart, tableCount);

            const auto head = directory.FindInside("head");
            const auto hhea = directory.FindInside("hhea");
            const auto hmtx = directory.FindInside("hmtx");
            const auto maxp = directory.FindInside("maxp");
            const auto cmap = directory.FindInside("cmap");
            if (!head || head->length < kHeadSize) {
                return Refuse("the 'head' table is missing or cut");
            }
            if (!hhea || hhea->length < kHheaSize) {
                return Refuse("the 'hhea' table is missing or cut");
            }
            if (!maxp || maxp->length < kMaxpSize) {
                return Refuse("the 'maxp' table is missing or cut");
            }
            if (!hmtx) {
                return Refuse("the 'hmtx' table is missing or lies outside the file");
            }
            if (!cmap) {
                return Refuse("the 'cmap' table is missing or lies outside the file");
            }

            const uint16_t unitsPerEm = bytes.U16(head->offset + kHeadUnitsPerEm);
            if (unitsPerEm < kMinUnitsPerEm || unitsPerEm > kMaxUnitsPerEm) {
                return Refuse("the units per em are out of range");
            }
            const uint16_t locaFormat = bytes.U16(head->offset + kHeadLocaFormat);
            if (locaFormat > 1) {
                return Refuse("the format of the 'loca' table is unknown");
            }
            const uint32_t glyphCount = bytes.U16(maxp->offset + kMaxpGlyphCount);
            if (glyphCount == 0) {
                return Refuse("the font has no glyph");
            }
            const uint32_t metricCount = bytes.U16(hhea->offset + kHheaMetricCount);
            if (metricCount == 0 || metricCount > glyphCount || metricCount * kLongMetricSize + (glyphCount - metricCount) * kBearingSize > hmtx->length) {
                return Refuse("the 'hmtx' table does not hold the metrics of every glyph");
            }

            if (auto characterMap = CheckCharacterMap(bytes, *cmap, patches); !characterMap) {
                return std::unexpected(characterMap.error());
            }

            // The parser takes the TrueType path for any `glyf`, else the CFF one
            if (directory.Find("glyf")) {
                const auto glyf = directory.FindInside("glyf");
                const auto loca = directory.FindInside("loca");
                if (!glyf || !loca) {
                    return Refuse("the 'glyf' or 'loca' table is missing or lies outside the file");
                }
                if (auto outlines = FontCheckDetail::CheckTrueTypeOutlines(bytes, *loca, *glyf, glyphCount, unitsPerEm, locaFormat != 0, patches); !outlines) {
                    return std::unexpected(outlines.error());
                }
            } else {
                const auto cff = directory.FindInside("CFF ");
                if (!cff) {
                    return Refuse("the font has no outlines that can be read");
                }
                if (auto outlines = FontCheckDetail::CheckCffOutlines(bytes.Slice(cff->offset, cff->length), glyphCount); !outlines) {
                    return std::unexpected(outlines.error());
                }
            }
            return FontOptionalTables{
                .kern = IsReadable(bytes, directory, "kern", &FontCheckDetail::IsKerningReadable),
                .gpos = IsReadable(bytes, directory, "GPOS", &FontCheckDetail::IsPositioningReadable),
                .name = IsReadable(bytes, directory, "name", &FontCheckDetail::IsNameReadable),
            };
        }

    }  // namespace

    std::expected<FontOptionalTables, StringView> CheckFontData(Span<uint8_t> data) {
        Vector<FontPatch> patches;
        // The bytes of a hostile file may serve two tables at once, so a rewritten file is checked again as a whole
        for (int pass = 0; pass < 2; ++pass) {
            patches.clear();
            auto checked = Validate(FontBytes(data), patches);
            if (!checked || patches.empty()) {
                return checked;
            }
            for (const FontPatch& patch : patches) {
                data[patch.offset] = patch.value;
            }
        }
        return Refuse("the data the parser needs rewritten is shared with another table");
    }

}  // namespace BECore
