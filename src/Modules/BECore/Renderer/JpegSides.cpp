#include "JpegSides.h"

namespace BECore {

    namespace {

        constexpr Array<uint8_t, 2> kJpegSignature = {0xFF, 0xD8};
        constexpr uint8_t kJpegMarker = 0xFF;
        constexpr uint8_t kJpegStuffedByte = 0x00;
        constexpr uint8_t kJpegFirstRestart = 0xD0;
        constexpr uint8_t kJpegLastRestart = 0xD7;
        constexpr uint8_t kJpegEndOfImage = 0xD9;
        constexpr uint8_t kJpegStartOfScan = 0xDA;
        /// The markers of a frame header are this range without the three below
        constexpr uint8_t kJpegFirstFrame = 0xC0;
        constexpr uint8_t kJpegLastFrame = 0xCF;
        constexpr uint8_t kJpegHuffmanTables = 0xC4;
        constexpr uint8_t kJpegReserved = 0xC8;
        constexpr uint8_t kJpegArithmeticConditioning = 0xCC;
        /// A segment starts with its length, which counts these bytes too
        constexpr size_t kJpegLengthBytes = 2;
        /// Of a frame header, from its length: the length, the precision, the height, the width
        constexpr size_t kJpegHeightAt = 3;
        constexpr size_t kJpegWidthAt = 5;
        constexpr size_t kJpegFrameBytes = 7;

        bool IsJpegFrameHeader(uint8_t marker) {
            return marker >= kJpegFirstFrame && marker <= kJpegLastFrame && marker != kJpegHuffmanTables && marker != kJpegReserved && marker != kJpegArithmeticConditioning;
        }

        int ReadBigEndian16(Span<const uint8_t> bytes, size_t at) {
            return (bytes[at] << 8) | bytes[at + 1];
        }

        /// Where the marker after the compressed data of a scan starts: inside the data a marker byte is followed by a zero or a restart number
        size_t SkipJpegScan(Span<const uint8_t> bytes, size_t at) {
            for (; at + 1 < bytes.size(); ++at) {
                const uint8_t next = bytes[at + 1];
                if (bytes[at] == kJpegMarker && next != kJpegStuffedByte && next != kJpegMarker && (next < kJpegFirstRestart || next > kJpegLastRestart)) {
                    return at;
                }
            }
            return bytes.size();
        }

        std::unexpected<String> Damaged() {
            return std::unexpected(String("the JPEG is cut short or damaged"));
        }

    }  // namespace

    bool IsJpeg(Span<const uint8_t> bytes) {
        return bytes.size() >= kJpegSignature.size() && std::equal(kJpegSignature.begin(), kJpegSignature.end(), bytes.data());
    }

    std::expected<JpegSides, String> ReadJpegSides(Span<const uint8_t> bytes) {
        if (!IsJpeg(bytes)) {
            return Damaged();
        }
        Optional<JpegSides> sides;
        size_t at = kJpegSignature.size();
        while (at < bytes.size() && bytes[at] == kJpegMarker) {
            while (at < bytes.size() && bytes[at] == kJpegMarker) {
                ++at;
            }
            if (at == bytes.size()) {
                break;
            }
            const uint8_t marker = bytes[at++];
            if (marker == kJpegEndOfImage) {
                if (!sides) {
                    break;
                }
                return *sides;
            }
            if (bytes.size() - at < kJpegLengthBytes) {
                break;
            }
            const auto length = static_cast<size_t>(ReadBigEndian16(bytes, at));
            if (length < kJpegLengthBytes || length > bytes.size() - at) {
                break;
            }
            if (IsJpegFrameHeader(marker)) {
                // A second frame header could name other sides than the checked ones
                if (sides || length < kJpegFrameBytes) {
                    break;
                }
                sides = JpegSides{.width = ReadBigEndian16(bytes, at + kJpegWidthAt), .height = ReadBigEndian16(bytes, at + kJpegHeightAt)};
            }
            at += length;
            if (marker == kJpegStartOfScan) {
                at = SkipJpegScan(bytes, at);
            }
        }
        return Damaged();
    }

}  // namespace BECore
