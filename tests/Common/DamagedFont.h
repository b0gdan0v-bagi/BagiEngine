#pragma once

#include <BECore/Types/Types.h>
#include <cstdint>
#include <gtest/gtest.h>

namespace BECore::Tests {

    /// A big-endian number of a font file
    inline uint32_t FontNumber(const Vector<uint8_t>& bytes, size_t offset, size_t count) {
        uint32_t value = 0;
        for (size_t i = 0; i < count; ++i) {
            value = (value << 8) | bytes[offset + i];
        }
        return value;
    }

    /// Where the table @p tag of a TrueType file (not a collection) begins; 0 and a failed test for a file without it
    inline size_t FontTableOffset(const Vector<uint8_t>& bytes, StringView tag) {
        constexpr size_t kTableCount = 4;
        constexpr size_t kRecords = 12;
        constexpr size_t kRecordSize = 16;
        constexpr size_t kRecordOffset = 8;
        const size_t count = bytes.size() >= kRecords ? FontNumber(bytes, kTableCount, 2) : 0;
        for (size_t i = 0; i < count && kRecords + (i + 1) * kRecordSize <= bytes.size(); ++i) {
            const size_t record = kRecords + i * kRecordSize;
            if (StringView(reinterpret_cast<const char*>(bytes.data()) + record, tag.size()) == tag) {
                return FontNumber(bytes, record + kRecordOffset, 4);
            }
        }
        ADD_FAILURE() << "the font has no such table";
        return 0;
    }

    /// The shipped font @p bytes with `head.unitsPerEm` zeroed. CheckFontData() refuses it, while a parser that sizes by the line height
    /// (ImGui's) still reads it: a test of a missing check fails by its assertion, not by a crash
    inline Vector<uint8_t> DamageFont(Vector<uint8_t> bytes) {
        constexpr size_t kUnitsPerEm = 18;
        const size_t head = FontTableOffset(bytes, "head");
        if (head != 0 && head + kUnitsPerEm + 2 <= bytes.size()) {
            bytes[head + kUnitsPerEm] = 0;
            bytes[head + kUnitsPerEm + 1] = 0;
        }
        return bytes;
    }

}  // namespace BECore::Tests
