#pragma once

#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>

namespace BECore::Tests {

    /// The colour type of a PNG's header
    inline constexpr uint8_t kPngGray = 0;
    inline constexpr uint8_t kPngRgb = 2;
    inline constexpr uint8_t kPngGrayAlpha = 4;

    /**
     * @brief The bytes of a PNG of any depth and colour type, for what the engine's writers cannot make
     *
     * @p rows are the pixels row by row from the top as a PNG holds them (16-bit values big-endian), at most 65535 bytes with a filter byte per row.
     * The checksums are zero: the engine's reader checks none.
     */
    inline String BuildPng(uint32_t width, uint32_t height, uint8_t bitDepth, uint8_t colorType, Span<const uint8_t> rows) {
        const auto bigEndian = [](String& out, uint32_t value) {
            for (int shift = 24; shift >= 0; shift -= 8) {
                out.push_back(static_cast<char>((value >> shift) & 0xFF));
            }
        };
        const auto chunk = [&bigEndian](String& out, StringView type, const String& data) {
            bigEndian(out, static_cast<uint32_t>(data.size()));
            out.append(type.begin(), type.end());
            out.append(data);
            bigEndian(out, 0);
        };

        String header;
        bigEndian(header, width);
        bigEndian(header, height);
        header.push_back(static_cast<char>(bitDepth));
        header.push_back(static_cast<char>(colorType));
        header.append(3, '\0');

        String filtered;
        const size_t rowBytes = rows.size() / height;
        for (uint32_t row = 0; row < height; ++row) {
            filtered.push_back('\0');
            const auto* const begin = reinterpret_cast<const char*>(rows.data()) + static_cast<size_t>(row) * rowBytes;
            filtered.append(begin, begin + rowBytes);
        }

        // A zlib stream of one stored block
        String data;
        data.push_back('\x78');
        data.push_back('\x01');
        data.push_back('\x01');
        const auto length = static_cast<uint16_t>(filtered.size());
        for (const uint16_t value : {length, static_cast<uint16_t>(~length)}) {
            data.push_back(static_cast<char>(value & 0xFF));
            data.push_back(static_cast<char>(value >> 8));
        }
        data.append(filtered);
        bigEndian(data, 0);

        String png("\x89PNG\r\n\x1A\n", 8);
        chunk(png, "IHDR", header);
        chunk(png, "IDAT", data);
        chunk(png, "IEND", String());
        return png;
    }

}  // namespace BECore::Tests
