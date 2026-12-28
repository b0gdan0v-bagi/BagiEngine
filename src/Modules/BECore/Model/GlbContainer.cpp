#include "GlbContainer.h"

#include <BECore/Math/NumberUtils.h>
#include <bit>

namespace BECore {

    namespace {

        static_assert(std::endian::native == std::endian::little, "glTF is little-endian and its numbers are copied as they are");

        constexpr uint32_t kGlbMagic = 0x46546C67;     // "glTF"
        constexpr uint32_t kJsonChunk = 0x4E4F534A;    // "JSON"
        constexpr uint32_t kBinaryChunk = 0x004E4942;  // "BIN\0"
        constexpr uint32_t kGlbVersion = 2;
        constexpr size_t kWordSize = sizeof(uint32_t);
        constexpr size_t kHeaderSize = 3 * kWordSize;       // magic, version, length
        constexpr size_t kChunkHeaderSize = 2 * kWordSize;  // length, type

        uint32_t ReadWord(Span<const uint8_t> bytes, size_t offset) {
            uint32_t value = 0;
            std::memcpy(&value, bytes.data() + offset, sizeof(value));
            return value;
        }

        void AppendWord(Vector<uint8_t>& out, size_t value) {
            const uint32_t word = static_cast<uint32_t>(value);
            const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&word);
            out.insert(out.end(), bytes, bytes + sizeof(word));
        }

        void AppendChunk(Vector<uint8_t>& out, uint32_t type, const void* data, size_t size, uint8_t padding) {
            const size_t padded = AlignUp(size, size_t{kWordSize});
            AppendWord(out, padded);
            AppendWord(out, type);
            const uint8_t* bytes = static_cast<const uint8_t*>(data);
            out.insert(out.end(), bytes, bytes + size);
            out.resize(out.size() + (padded - size), padding);
        }

    }  // namespace

    std::expected<GlbChunks, String> SplitGlb(Span<const uint8_t> bytes) {
        if (bytes.size() < kHeaderSize) {
            return std::unexpected(String("the file is shorter than a glb header"));
        }
        if (ReadWord(bytes, 0) != kGlbMagic) {
            return std::unexpected(String("not a glb file: it does not start with 'glTF'"));
        }
        if (const uint32_t version = ReadWord(bytes, kWordSize); version != kGlbVersion) {
            return std::unexpected(Format("glb version {} is not supported, only {}", version, kGlbVersion));
        }
        const size_t length = ReadWord(bytes, 2 * kWordSize);
        if (length < kHeaderSize || length > bytes.size()) {
            return std::unexpected(Format("the header says {} bytes and the file has {}", length, bytes.size()));
        }

        GlbChunks chunks;
        bool hasJson = false;
        bool hasBinary = false;
        size_t offset = kHeaderSize;
        while (offset < length) {
            if (length - offset < kChunkHeaderSize) {
                return std::unexpected(String("a chunk header is cut off"));
            }
            const size_t size = ReadWord(bytes, offset);
            const uint32_t type = ReadWord(bytes, offset + kWordSize);
            offset += kChunkHeaderSize;
            if (size > length - offset) {
                return std::unexpected(String("a chunk runs past the end of the file"));
            }
            const Span<const uint8_t> data(bytes.data() + offset, size);
            const Span<const uint8_t> chunk(bytes.data() + offset - kChunkHeaderSize, kChunkHeaderSize + size);
            offset += size;

            if (!hasJson) {
                if (type != kJsonChunk) {
                    return std::unexpected(String("the first chunk is not JSON"));
                }
                chunks.json = StringView(reinterpret_cast<const char*>(data.data()), data.size());
                hasJson = true;
            } else if (type == kJsonChunk) {
                return std::unexpected(String("a second JSON chunk"));
            } else if (type == kBinaryChunk) {
                if (hasBinary) {
                    return std::unexpected(String("a second BIN chunk"));
                }
                chunks.binary = data;
                hasBinary = true;
            } else {
                chunks.others.push_back(chunk);
            }
        }
        if (!hasJson) {
            return std::unexpected(String("the file has no JSON chunk"));
        }
        return chunks;
    }

    Vector<uint8_t> JoinGlb(const GlbChunks& chunks) {
        Vector<uint8_t> file;
        AppendWord(file, kGlbMagic);
        AppendWord(file, kGlbVersion);
        AppendWord(file, 0);  // the length, known at the end
        AppendChunk(file, kJsonChunk, chunks.json.data(), chunks.json.size(), ' ');
        if (!chunks.binary.empty()) {
            AppendChunk(file, kBinaryChunk, chunks.binary.data(), chunks.binary.size(), 0);
        }
        for (const Span<const uint8_t> other : chunks.others) {
            file.insert(file.end(), other.begin(), other.end());
        }
        const uint32_t length = static_cast<uint32_t>(file.size());
        std::memcpy(file.data() + 2 * kWordSize, &length, sizeof(length));
        return file;
    }

}  // namespace BECore
