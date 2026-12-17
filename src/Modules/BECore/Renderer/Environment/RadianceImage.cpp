#include "RadianceImage.h"

#include <cmath>

namespace BECore {

    namespace {

        constexpr StringView kSignatureRadiance = "#?RADIANCE";
        constexpr StringView kSignatureRgbe = "#?RGBE";
        constexpr StringView kFormatKey = "FORMAT=";
        constexpr StringView kFormatRgbe = "32-bit_rle_rgbe";
        /// The header (lines up to the resolution line) is short; a file that has none in this many bytes is no Radiance file
        constexpr size_t kMaxHeaderBytes = 8192;

        constexpr size_t kChannels = 4;
        /// The run-length rows of the new style exist only for these widths; other widths are flat
        constexpr uint32_t kMinRunLengthWidth = 8;
        constexpr uint32_t kMaxRunLengthWidth = 0x7FFF;
        constexpr uint8_t kRunLengthMarker = 2;
        constexpr uint8_t kRunFlag = 128;
        constexpr uint32_t kMaxRunLength = 127;
        constexpr size_t kRunLengthRowHeaderBytes = 4;
        /// The shortest a run of a channel can be coded: a count and a value
        constexpr size_t kShortestChannelCodeBytes = 2;
        constexpr uint32_t kByteBits = 8;
        constexpr int kExponentBias = 128 + 8;

        bool IsRunLengthWidth(uint32_t width) {
            return width >= kMinRunLengthWidth && width <= kMaxRunLengthWidth;
        }

        /// The fewest bytes a row of @p width pixels can take in either coding, so the rest of the file bounds how many rows it can hold
        uint64_t MinRowBytes(uint32_t width) {
            const uint64_t flat = static_cast<uint64_t>(width) * kChannels;
            if (!IsRunLengthWidth(width)) {
                return flat;
            }
            const uint64_t runs = (static_cast<uint64_t>(width) + kMaxRunLength - 1) / kMaxRunLength;
            return std::min(flat, kRunLengthRowHeaderBytes + kChannels * runs * kShortestChannelCodeBytes);
        }

        class Reader {
        public:
            explicit Reader(Span<const uint8_t> bytes) : _bytes(bytes) {}

            [[nodiscard]] size_t Left() const {
                return _bytes.size() - _position;
            }

            [[nodiscard]] bool ReadByte(uint8_t& value) {
                if (Left() < 1) {
                    return false;
                }
                value = _bytes[_position++];
                return true;
            }

            [[nodiscard]] Optional<Span<const uint8_t>> Take(size_t count) {
                if (Left() < count) {
                    return std::nullopt;
                }
                const Span<const uint8_t> taken = _bytes.subspan(_position, count);
                _position += count;
                return taken;
            }

            [[nodiscard]] Optional<Span<const uint8_t>> Peek(size_t count) const {
                if (Left() < count) {
                    return std::nullopt;
                }
                return _bytes.subspan(_position, count);
            }

            /// The text up to a newline (not included), within the header's limit; nothing when the line does not end
            [[nodiscard]] Optional<StringView> ReadLine() {
                const size_t limit = std::min(_bytes.size(), kMaxHeaderBytes);
                for (size_t at = _position; at < limit; ++at) {
                    if (_bytes[at] == '\n') {
                        const StringView line{reinterpret_cast<const char*>(_bytes.data() + _position), at - _position};
                        _position = at + 1;
                        return line;
                    }
                }
                return std::nullopt;
            }

        private:
            Span<const uint8_t> _bytes;
            size_t _position = 0;
        };

        /// Reads the token after @p text's current place as a positive number; the text is cut after it
        bool TakeNumber(StringView& text, uint32_t& value) {
            const char* first = text.data();
            const auto [end, error] = std::from_chars(first, first + text.size(), value);
            if (error != std::errc{} || end == first) {
                return false;
            }
            text.remove_prefix(static_cast<size_t>(end - first));
            return true;
        }

        /// `-Y <height> +X <width>`: the only orientation read (the usual one, row 0 on top, left to right)
        bool ParseResolution(StringView line, uint32_t& width, uint32_t& height) {
            constexpr StringView kRows = "-Y ";
            constexpr StringView kColumns = " +X ";
            if (!line.starts_with(kRows)) {
                return false;
            }
            line.remove_prefix(kRows.size());
            if (!TakeNumber(line, height) || !line.starts_with(kColumns)) {
                return false;
            }
            line.remove_prefix(kColumns.size());
            return TakeNumber(line, width) && line.empty();
        }

        Vec3 RgbeToLinear(const uint8_t* rgbe) {
            if (rgbe[3] == 0) {
                return {};
            }
            const float scale = std::ldexp(1.0f, static_cast<int>(rgbe[3]) - kExponentBias);
            return {static_cast<float>(rgbe[0]) * scale, static_cast<float>(rgbe[1]) * scale, static_cast<float>(rgbe[2]) * scale};
        }

        /// One row of the new run-length style: the four channels one after another, each coded in runs and literals
        std::expected<void, String> ReadRunLengthRow(Reader& reader, uint32_t width, Vector<uint8_t>& row) {
            for (size_t channel = 0; channel < kChannels; ++channel) {
                uint32_t x = 0;
                while (x < width) {
                    uint8_t count = 0;
                    if (!reader.ReadByte(count)) {
                        return std::unexpected(String("the Radiance image is cut short in a row"));
                    }
                    const bool run = count > kRunFlag;
                    const uint32_t length = run ? count - kRunFlag : count;
                    if (length == 0 || length > width - x) {
                        return std::unexpected(String("a run of the Radiance image is empty or goes past its row"));
                    }
                    if (run) {
                        uint8_t value = 0;
                        if (!reader.ReadByte(value)) {
                            return std::unexpected(String("the Radiance image is cut short in a row"));
                        }
                        for (uint32_t i = 0; i < length; ++i) {
                            row[(x + i) * kChannels + channel] = value;
                        }
                    } else {
                        const auto literal = reader.Take(length);
                        if (!literal) {
                            return std::unexpected(String("the Radiance image is cut short in a row"));
                        }
                        for (uint32_t i = 0; i < length; ++i) {
                            row[(x + i) * kChannels + channel] = (*literal)[i];
                        }
                    }
                    x += length;
                }
            }
            return {};
        }

    }  // namespace

    std::expected<RadianceImage, String> ReadRadianceImage(Span<const uint8_t> file, uint32_t maxSide) {
        Reader reader(file);
        const auto signature = reader.ReadLine();
        if (!signature || (*signature != kSignatureRadiance && *signature != kSignatureRgbe)) {
            return std::unexpected(String("not a Radiance image: the first line is not #?RADIANCE or #?RGBE"));
        }
        // The header lines up to a blank one; only FORMAT says anything the reader needs
        while (true) {
            const auto line = reader.ReadLine();
            if (!line) {
                return std::unexpected(String("the Radiance header does not end"));
            }
            if (line->empty()) {
                break;
            }
            if (line->starts_with(kFormatKey) && line->substr(kFormatKey.size()) != kFormatRgbe) {
                // The line is the file's own text, so it is not repeated: a log line made of it could hold a control character
                return std::unexpected(Format("the Radiance image has another FORMAT, only {} is read", kFormatRgbe));
            }
        }
        const auto resolution = reader.ReadLine();
        uint32_t width = 0;
        uint32_t height = 0;
        if (!resolution || !ParseResolution(*resolution, width, height)) {
            return std::unexpected(String("the Radiance resolution line is not `-Y <height> +X <width>`"));
        }
        if (width == 0 || height == 0 || width > maxSide || height > maxSide) {
            return std::unexpected(Format("the Radiance image is {} x {}: a side must be 1 to {}", width, height, maxSide));
        }
        if (static_cast<uint64_t>(height) * MinRowBytes(width) > reader.Left()) {
            return std::unexpected(Format("the Radiance image says {} x {}, the file is too short to hold it", width, height));
        }

        RadianceImage image;
        image.width = width;
        image.height = height;
        image.texels.resize(static_cast<size_t>(width) * height);
        Vector<uint8_t> row(static_cast<size_t>(width) * kChannels);
        for (uint32_t y = 0; y < height; ++y) {
            const auto head = reader.Peek(kRunLengthRowHeaderBytes);
            const bool runLength = IsRunLengthWidth(width) && head && (*head)[0] == kRunLengthMarker && (*head)[1] == kRunLengthMarker && (((*head)[2] & kRunFlag) == 0);
            if (runLength) {
                const uint32_t declared = ((*head)[2] << kByteBits) | (*head)[3];
                if (declared != width) {
                    return std::unexpected(Format("a Radiance row says it is {} wide, the image is {}", declared, width));
                }
                static_cast<void>(reader.Take(kRunLengthRowHeaderBytes));
                if (const auto done = ReadRunLengthRow(reader, width, row); !done) {
                    return std::unexpected(done.error());
                }
            } else {
                const auto flat = reader.Take(row.size());
                if (!flat) {
                    return std::unexpected(String("the Radiance image is cut short in a row"));
                }
                std::copy(flat->begin(), flat->end(), row.begin());
            }
            for (uint32_t x = 0; x < width; ++x) {
                image.texels[static_cast<size_t>(y) * width + x] = RgbeToLinear(row.data() + static_cast<size_t>(x) * kChannels);
            }
        }
        return image;
    }

}  // namespace BECore
