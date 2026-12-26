#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/Sha256.h>
#include <gtest/gtest.h>

#ifdef PLATFORM_MACOS
#include <zlib.h>
#endif

// An APK read back as a phone reads it, for the tests of what writes one

namespace BECore::Tests {

    inline constexpr size_t kEndRecordBytes = 22;
    inline constexpr size_t kMegabyte = 1024 * 1024;

    inline Span<const uint8_t> BytesOf(StringView text) {
        return {reinterpret_cast<const uint8_t*>(text.data()), text.size()};
    }

    inline Vector<uint8_t> CopyOf(Span<const uint8_t> data) {
        return Vector<uint8_t>(data.begin(), data.end());
    }

    /// A little-endian number of @p size bytes at @p at; 0 past the end
    inline uint64_t Number(Span<const uint8_t> data, size_t at, size_t size) {
        uint64_t value = 0;
        if (at + size <= data.size()) {
            for (size_t index = size; index > 0; --index) {
                value = (value << 8) | data[at + index - 1];
            }
        }
        return value;
    }

    /// Values of the v2 block, each behind its length of 32 bits
    struct Values {
        Span<const uint8_t> data;
        size_t at = 0;

        uint32_t Next() {
            const auto value = static_cast<uint32_t>(Number(data, at, sizeof(uint32_t)));
            at += sizeof(uint32_t);
            return value;
        }

        Span<const uint8_t> Value() {
            const size_t length = Next();
            if (at > data.size() || length > data.size() - at) {
                at = data.size() + 1;
                return {};
            }
            at += length;
            return data.subspan(at - length, length);
        }

        [[nodiscard]] bool Ended() const {
            return at == data.size();
        }
    };

    struct ReadEntry {
        String name;
        uint16_t method = 0;
        uint16_t date = 0;
        size_t dataAt = 0;
        size_t packed = 0;
        /// As it is after the deflate is undone, where that can be done
        Vector<uint8_t> content;
    };

    struct ReadApk {
        /// Why the signature does not hold for the bytes of the file; empty when it does
        String failure;
        Vector<uint8_t> signedData;
        Vector<uint8_t> signature;
        Vector<uint8_t> certificate;
        Vector<uint8_t> publicKey;
        Vector<ReadEntry> entries;
    };

    inline void DigestChunks(Vector<uint8_t>& digests, Span<const uint8_t> section) {
        for (size_t start = 0; start < section.size(); start += kMegabyte) {
            const size_t size = eastl::min(kMegabyte, section.size() - start);
            const uint8_t prefix[] = {0xA5, static_cast<uint8_t>(size), static_cast<uint8_t>(size >> 8), static_cast<uint8_t>(size >> 16), static_cast<uint8_t>(size >> 24)};
            Sha256Hasher hasher;
            hasher.Update(prefix);
            hasher.Update(section.subspan(start, size));
            const Sha256Digest digest = hasher.Finish();
            digests.insert(digests.end(), digest.begin(), digest.end());
        }
    }

    inline Vector<uint8_t> Content(Span<const uint8_t> packed, uint16_t method, size_t size) {
        if (method == 0) {
            return CopyOf(packed);
        }
        Vector<uint8_t> content(size + 1);
#ifdef PLATFORM_MACOS
        z_stream stream{};
        EXPECT_EQ(inflateInit2(&stream, -MAX_WBITS), Z_OK);
        stream.next_in = const_cast<Bytef*>(packed.data());
        stream.avail_in = static_cast<uInt>(packed.size());
        stream.next_out = content.data();
        stream.avail_out = static_cast<uInt>(content.size());
        EXPECT_EQ(inflate(&stream, Z_FINISH), Z_STREAM_END);
        content.resize(stream.total_out);
        inflateEnd(&stream);
#endif
        return content;
    }

    /// Reads @p data as a phone does: the block of the signature, the digest it signs and, when that holds, the entries
    inline ReadApk ReadApkFile(const Vector<uint8_t>& data) {
        ReadApk apk;
        const Span<const uint8_t> all = data;
        const auto fails = [&apk](StringView reason) {
            apk.failure = String(reason.data(), reason.size());
            return apk;
        };
        if (data.size() < kEndRecordBytes) {
            return fails("too short");
        }
        const size_t endAt = data.size() - kEndRecordBytes;
        const size_t count = Number(all, endAt + 10, 2);
        const size_t directorySize = Number(all, endAt + 12, 4);
        const size_t directoryAt = Number(all, endAt + 16, 4);
        if (Number(all, endAt, 4) != 0x06054B50 || directoryAt + directorySize != endAt || directoryAt < 32) {
            return fails("no end record");
        }
        const StringView magic(reinterpret_cast<const char*>(data.data()) + directoryAt - 16, 16);
        const uint64_t size = Number(all, directoryAt - 24, 8);
        if (magic != "APK Sig Block 42" || size + 8 > directoryAt) {
            return fails("no signing block");
        }
        const size_t blockAt = directoryAt - size - 8;
        const uint64_t pairSize = Number(all, blockAt + 8, 8);
        if (Number(all, blockAt, 8) != size || pairSize + 8 + 24 != size || Number(all, blockAt + 16, 4) != 0x7109871A) {
            return fails("a bad signing block");
        }
        Values block{all.subspan(blockAt + 20, pairSize - 4)};
        Values signers{block.Value()};
        Values signer{signers.Value()};
        const Span<const uint8_t> signedData = signer.Value();
        Values signatures{signer.Value()};
        const Span<const uint8_t> publicKey = signer.Value();
        Values stored{signatures.Value()};
        const uint32_t algorithm = stored.Next();
        const Span<const uint8_t> signature = stored.Value();
        Values signedValues{signedData};
        Values digests{signedValues.Value()};
        Values digest{digests.Value()};
        Values certificates{signedValues.Value()};
        const Span<const uint8_t> certificate = certificates.Value();
        const Span<const uint8_t> attributes = signedValues.Value();
        const uint32_t digestAlgorithm = digest.Next();
        const Span<const uint8_t> digestValue = digest.Value();
        if (!block.Ended() || !signers.Ended() || !signer.Ended() || !signedValues.Ended() || !attributes.empty() || algorithm != 0x0103 || digestAlgorithm != 0x0103) {
            return fails("a bad signer");
        }
        apk.signedData = CopyOf(signedData);
        apk.signature = CopyOf(signature);
        apk.certificate = CopyOf(certificate);
        apk.publicKey = CopyOf(publicKey);

        // The end record is digested with the offset the directory had before the block came in
        Vector<uint8_t> unsignedEnd = CopyOf(all.subspan(endAt));
        for (size_t index = 0; index < 4; ++index) {
            unsignedEnd[16 + index] = static_cast<uint8_t>(blockAt >> (8 * index));
        }
        Vector<uint8_t> chunks;
        DigestChunks(chunks, all.subspan(0, blockAt));
        DigestChunks(chunks, all.subspan(directoryAt, directorySize));
        DigestChunks(chunks, unsignedEnd);
        const auto chunkCount = static_cast<uint32_t>(chunks.size() / sizeof(Sha256Digest));
        const uint8_t prefix[] = {0x5A, static_cast<uint8_t>(chunkCount), static_cast<uint8_t>(chunkCount >> 8), static_cast<uint8_t>(chunkCount >> 16), static_cast<uint8_t>(chunkCount >> 24)};
        Sha256Hasher hasher;
        hasher.Update(prefix);
        hasher.Update(chunks);
        const Sha256Digest expected = hasher.Finish();
        if (digestValue.size() != expected.size() || !eastl::equal(expected.begin(), expected.end(), digestValue.begin())) {
            return fails("the digest is not that of the bytes");
        }

        size_t at = directoryAt;
        for (size_t index = 0; index < count; ++index) {
            ReadEntry& entry = apk.entries.push_back();
            entry.method = static_cast<uint16_t>(Number(all, at + 10, 2));
            entry.date = static_cast<uint16_t>(Number(all, at + 14, 2));
            entry.packed = Number(all, at + 20, 4);
            const size_t unpacked = Number(all, at + 24, 4);
            const size_t nameSize = Number(all, at + 28, 2);
            const size_t localAt = Number(all, at + 42, 4);
            entry.name = String(reinterpret_cast<const char*>(data.data()) + at + 46, nameSize);
            entry.dataAt = localAt + 30 + Number(all, localAt + 26, 2) + Number(all, localAt + 28, 2);
            entry.content = Content(all.subspan(entry.dataAt, entry.packed), entry.method, unpacked);
            // The local header says what the directory says
            EXPECT_EQ(Number(all, localAt + 14, 4), Number(all, at + 16, 4)) << entry.name.c_str();
            EXPECT_EQ(Number(all, localAt + 18, 4), entry.packed) << entry.name.c_str();
            EXPECT_EQ(Number(all, localAt + 22, 4), unpacked) << entry.name.c_str();
            at += 46 + nameSize;
        }
        return apk;
    }

}  // namespace BECore::Tests
