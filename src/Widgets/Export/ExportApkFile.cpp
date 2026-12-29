#include "ExportApkFile.h"

#include <BECore/File/File.h>
#include <BECore/File/FileStream.h>
#include <BECore/Text/Utf8.h>
#include <BECore/Utils/AsciiText.h>
#include <BECore/Utils/ScopeGuard.h>
#include <BECore/Utils/Sha256.h>
#include <SDL3/SDL_iostream.h>

#ifdef PLATFORM_MACOS
#include <zlib.h>
#endif

namespace BECore {

    namespace {

        /// The system maps a stored library straight from the APK, so it starts on a page of the largest size a phone has
        constexpr uint16_t kLibraryAlignment = 16 * 1024;
        constexpr uint16_t kStoredAlignment = 4;
        constexpr StringView kLibrarySuffix = ".so";
        /// The system reads the table of resources in place
        constexpr StringView kStoredName = "resources.arsc";
        /// Pictures and sounds that are compressed already, which deflate would only make slower to open
        constexpr StringView kStoredSuffixes[] = {".png", ".jpg", ".jpeg", ".webp", ".gif", ".ktx2", ".ogg", ".opus", ".mp3", ".flac", ".aac", ".m4a", ".mp4", ".webm"};

        /// The fields of a zip without zip64, which is not written
        constexpr uint64_t kZipLimit = 0xFFFFFFFF;
        constexpr size_t kMaxEntries = 0xFFFF;
        constexpr size_t kMaxNameBytes = 0xFFFF;
        /// Of a refused name, what its message shows
        constexpr size_t kShownNameBytes = 80;
        constexpr uint32_t kLocalSignature = 0x04034B50;
        constexpr uint32_t kCentralSignature = 0x02014B50;
        constexpr uint32_t kEndSignature = 0x06054B50;
        constexpr size_t kLocalHeaderBytes = 30;
        /// Where a local header has its CRC and the two sizes, written once the data is
        constexpr uint64_t kLocalSizesAt = 14;
        constexpr uint16_t kZipVersion = 20;
        constexpr uint16_t kUtf8NameFlag = 0x0800;
        constexpr uint16_t kMethodStored = 0;
        constexpr uint16_t kMethodDeflated = 8;
        /// 1981-01-01 00:00 in the DOS form: the same content gives the same entries
        constexpr uint16_t kDosTime = 0;
        constexpr uint16_t kDosDate = (1 << 9) | (1 << 5) | 1;
        /// The extra field zipalign and apksigner pad with: its id, its size, the alignment, then zeros
        constexpr uint16_t kAlignmentExtraId = 0xD935;
        constexpr size_t kAlignmentExtraBytes = 6;
        constexpr size_t kExtraHeaderBytes = 4;

        constexpr uint32_t kSignatureBlockId = 0x7109871A;
        /// RSASSA-PKCS1-v1_5 with SHA-256, over chunked SHA-256 digests of the content
        constexpr uint32_t kSignatureAlgorithm = 0x0103;
        constexpr StringView kSigningBlockMagic = "APK Sig Block 42";
        /// The piece of the digest, and of every read
        constexpr size_t kChunkBytes = 1024 * 1024;
        constexpr uint8_t kChunkPrefix = 0xA5;
        constexpr uint8_t kDigestsPrefix = 0x5A;

        /// CRC-32 of zip (ISO 3309), by a table of our own: SDL_crc32 gives the same sum but keeps no table and is several times slower,
        /// which counts over an APK of hundreds of megabytes
        struct CrcTable {
            uint32_t rows[256];
        };

        constexpr CrcTable MakeCrcTable() {
            constexpr uint32_t kPolynomial = 0xEDB88320;
            CrcTable table{};
            for (uint32_t index = 0; index < 256; ++index) {
                uint32_t value = index;
                for (int bit = 0; bit < 8; ++bit) {
                    value = (value & 1) != 0 ? (value >> 1) ^ kPolynomial : value >> 1;
                }
                table.rows[index] = value;
            }
            return table;
        }

        constexpr CrcTable kCrcTable = MakeCrcTable();

        uint32_t UpdateCrc(uint32_t crc, Span<const uint8_t> data) {
            crc = ~crc;
            for (const uint8_t byte : data) {
                crc = kCrcTable.rows[(crc ^ byte) & 0xFF] ^ (crc >> 8);
            }
            return ~crc;
        }

        // --- little-endian values --------------------------------------------------------------------------

        template <typename TValue>
        void Put(Vector<uint8_t>& out, TValue value) {
            for (size_t index = 0; index < sizeof(TValue); ++index) {
                out.push_back(static_cast<uint8_t>(value >> (8 * index)));
            }
        }

        void PutBytes(Vector<uint8_t>& out, Span<const uint8_t> data) {
            out.insert(out.end(), data.begin(), data.end());
        }

        Span<const uint8_t> AsBytes(StringView text) {
            return {reinterpret_cast<const uint8_t*>(text.data()), text.size()};
        }

        // --- the entries -----------------------------------------------------------------------------------

        ExportOutcome CheckName(StringView name) {
            const auto refused = [name](StringView reason) { return std::unexpected(Format("an APK cannot take a file named '{}'{}", Utf8::CutToBytes(name, kShownNameBytes), reason)); };
            if (name.size() > kMaxNameBytes) {
                return refused(": its name is too long");
            }
            if (name.find('\\') != StringView::npos || name.find('\0') != StringView::npos) {
                return refused("");
            }
            for (size_t start = 0; start <= name.size();) {
                size_t end = name.find('/', start);
                end = end == StringView::npos ? name.size() : end;
                const StringView part = name.substr(start, end - start);
                if (part.empty() || part == "." || part == "..") {
                    return refused("");
                }
                start = end + 1;
            }
            for (size_t at = 0; at < name.size();) {
                const size_t start = at;
                // A replacement character the name did not hold itself is a byte that is no UTF-8
                if (Utf8::DecodeNext(name, at) == Utf8::kReplacement && at == start + 1) {
                    return refused(": its name is no text");
                }
            }
            return {};
        }

        /// The alignment of a stored entry; 0 for one that is deflated
        uint16_t Alignment(StringView name) {
            if (AsciiText::EndsWithIgnoreCase(name, kLibrarySuffix)) {
                return kLibraryAlignment;
            }
            if (name == kStoredName) {
                return kStoredAlignment;
            }
            for (const StringView suffix : kStoredSuffixes) {
                if (AsciiText::EndsWithIgnoreCase(name, suffix)) {
                    return kStoredAlignment;
                }
            }
            return 0;
        }

        /// The extra field that moves data which would start at @p dataAt to a multiple of @p alignment
        Vector<uint8_t> Padding(uint64_t dataAt, uint16_t alignment) {
            Vector<uint8_t> extra;
            size_t size = static_cast<size_t>((alignment - dataAt % alignment) % alignment);
            if (size == 0) {
                return extra;
            }
            while (size < kAlignmentExtraBytes) {
                size += alignment;
            }
            Put(extra, kAlignmentExtraId);
            Put(extra, static_cast<uint16_t>(size - kExtraHeaderBytes));
            Put(extra, alignment);
            extra.resize(size, 0);
            return extra;
        }

        ExportOutcome CheckFits(uint64_t value) {
            if (value >= kZipLimit) {
                return std::unexpected(String("the APK would be 4 GB or more, which its format cannot hold"));
            }
            return {};
        }

        String WriteError(const Path& apk, StringView reason) {
            return Format("cannot write {}: {}", apk.View(), reason);
        }

        /// The APK while its entries are written, which goes back to fill in what only the data tells
        class Output {
        public:
            Output(SDL_IOStream* stream, const Path& apk) : _stream(stream), _apk(apk) {}

            ExportOutcome Write(Span<const uint8_t> data) {
                if (!data.empty() && SDL_WriteIO(_stream, data.data(), data.size()) != data.size()) {
                    return std::unexpected(WriteError(_apk, SDL_GetError()));
                }
                _at += data.size();
                return {};
            }

            /// Writes over what is at @p position and comes back to the end
            ExportOutcome Patch(uint64_t position, Span<const uint8_t> data) {
                if (SDL_SeekIO(_stream, static_cast<Sint64>(position), SDL_IO_SEEK_SET) < 0 || SDL_WriteIO(_stream, data.data(), data.size()) != data.size() ||
                    SDL_SeekIO(_stream, static_cast<Sint64>(_at), SDL_IO_SEEK_SET) < 0) {
                    return std::unexpected(WriteError(_apk, SDL_GetError()));
                }
                return {};
            }

            [[nodiscard]] uint64_t At() const {
                return _at;
            }

        private:
            SDL_IOStream* _stream;
            const Path& _apk;
            uint64_t _at = 0;
        };

        /// What the central directory says of an entry that was written
        struct Written {
            uint16_t flags = 0;
            uint16_t method = kMethodStored;
            uint32_t crc = 0;
            uint32_t size = 0;
            uint32_t packed = 0;
            uint32_t offset = 0;
        };

#ifdef PLATFORM_MACOS

        constexpr bool kCanDeflate = true;

        /// The raw deflate stream of an entry's data, written as it comes
        class Deflater {
        public:
            Deflater() = default;
            Deflater(const Deflater&) = delete;
            Deflater& operator=(const Deflater&) = delete;
            ~Deflater() {
                if (_open) {
                    deflateEnd(&_stream);
                }
            }

            /// @p buffer takes the output on its way to the file and outlives the stream
            ExportOutcome Start(Vector<uint8_t>& buffer) {
                constexpr int kMemoryLevel = 8;
                if (deflateInit2(&_stream, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -MAX_WBITS, kMemoryLevel, Z_DEFAULT_STRATEGY) != Z_OK) {
                    return std::unexpected(String("zlib cannot start"));
                }
                _open = true;
                buffer.resize(kChunkBytes);
                _buffer = &buffer;
                return {};
            }

            /// Deflates @p data into @p out; @p finish ends the stream
            ExportOutcome Write(Span<const uint8_t> data, bool finish, Output& out) {
                _stream.next_in = const_cast<Bytef*>(data.data());
                _stream.avail_in = static_cast<uInt>(data.size());
                int result = Z_OK;
                do {
                    _stream.next_out = _buffer->data();
                    _stream.avail_out = static_cast<uInt>(_buffer->size());
                    result = deflate(&_stream, finish ? Z_FINISH : Z_NO_FLUSH);
                    if (result == Z_STREAM_ERROR) {
                        return std::unexpected(String("zlib cannot deflate"));
                    }
                    if (auto written = out.Write({_buffer->data(), _buffer->size() - _stream.avail_out}); !written) {
                        return written;
                    }
                } while (_stream.avail_out == 0 || (finish && result != Z_STREAM_END));
                return {};
            }

        private:
            z_stream _stream{};
            Vector<uint8_t>* _buffer = nullptr;
            bool _open = false;
        };

#else

        /// Only the Mac has a zlib to deflate with: elsewhere every entry is stored
        constexpr bool kCanDeflate = false;

        class Deflater {
        public:
            ExportOutcome Start(Vector<uint8_t>&) {
                return {};
            }

            ExportOutcome Write(Span<const uint8_t>, bool, Output&) {
                return {};
            }
        };

#endif

        /// The content of an entry, piece after piece, into @p take
        ExportOutcome ReadContent(const ExportApkEntry& entry, Vector<uint8_t>& buffer, FunctionRef<ExportOutcome(Span<const uint8_t> piece)> take) {
            if (entry.file.Empty()) {
                return take(entry.bytes);
            }
            auto file = File::Open(entry.file.View(), FileMode::Read);
            if (!file) {
                return std::unexpected(file.error());
            }
            buffer.resize(kChunkBytes);
            while (true) {
                const auto read = file->Read(buffer.data(), buffer.size());
                if (!read) {
                    return std::unexpected(Format("'{}': {}", entry.file.View(), read.error()));
                }
                if (*read == 0) {
                    return {};
                }
                if (auto taken = take({buffer.data(), *read}); !taken) {
                    return taken;
                }
            }
        }

        std::expected<Written, String> WriteEntry(const ExportApkEntry& entry, Output& out, Vector<uint8_t>& readBuffer, Vector<uint8_t>& deflateBuffer, FunctionRef<ExportOutcome()> checkpoint) {
            const StringView name(entry.name.data(), entry.name.size());
            const uint16_t alignment = Alignment(name);
            Written written;
            for (const char byte : name) {
                if (static_cast<uint8_t>(byte) >= 0x80) {
                    written.flags = kUtf8NameFlag;
                }
            }
            const bool deflated = alignment == 0 && kCanDeflate;
            written.method = deflated ? kMethodDeflated : kMethodStored;
            if (auto fits = CheckFits(out.At()); !fits) {
                return std::unexpected(fits.error());
            }
            written.offset = static_cast<uint32_t>(out.At());
            // Where nothing is deflated, what would be is stored and has to be aligned as every stored entry
            const uint16_t stored = alignment != 0 ? alignment : kStoredAlignment;
            const Vector<uint8_t> extra = deflated ? Vector<uint8_t>() : Padding(out.At() + kLocalHeaderBytes + name.size(), stored);

            Vector<uint8_t> header;
            Put(header, kLocalSignature);
            Put(header, kZipVersion);
            Put(header, written.flags);
            Put(header, written.method);
            Put(header, kDosTime);
            Put(header, kDosDate);
            // The CRC and the two sizes, filled in once the data is written
            Put(header, uint32_t{0});
            Put(header, uint32_t{0});
            Put(header, uint32_t{0});
            Put(header, static_cast<uint16_t>(name.size()));
            Put(header, static_cast<uint16_t>(extra.size()));
            PutBytes(header, AsBytes(name));
            PutBytes(header, extra);
            if (auto put = out.Write(header); !put) {
                return std::unexpected(put.error());
            }

            const uint64_t start = out.At();
            uint64_t size = 0;
            Deflater deflater;
            if (deflated) {
                if (auto started = deflater.Start(deflateBuffer); !started) {
                    return std::unexpected(started.error());
                }
            }
            const auto take = [&](Span<const uint8_t> piece) -> ExportOutcome {
                if (auto checked = checkpoint(); !checked) {
                    return checked;
                }
                written.crc = UpdateCrc(written.crc, piece);
                size += piece.size();
                return deflated ? deflater.Write(piece, false, out) : out.Write(piece);
            };
            if (auto read = ReadContent(entry, readBuffer, take); !read) {
                return std::unexpected(read.error());
            }
            if (deflated) {
                if (auto ended = deflater.Write({}, true, out); !ended) {
                    return std::unexpected(ended.error());
                }
            }
            for (const uint64_t value : {size, out.At()}) {
                if (auto fits = CheckFits(value); !fits) {
                    return std::unexpected(fits.error());
                }
            }
            written.size = static_cast<uint32_t>(size);
            written.packed = static_cast<uint32_t>(out.At() - start);
            Vector<uint8_t> sizes;
            Put(sizes, written.crc);
            Put(sizes, written.packed);
            Put(sizes, written.size);
            if (auto patched = out.Patch(written.offset + kLocalSizesAt, sizes); !patched) {
                return std::unexpected(patched.error());
            }
            return written;
        }

        Vector<uint8_t> CentralDirectory(Span<const ExportApkEntry> entries, Span<const Written> written) {
            Vector<uint8_t> directory;
            for (size_t index = 0; index < written.size(); ++index) {
                const Written& entry = written[index];
                const StringView name(entries[index].name.data(), entries[index].name.size());
                Put(directory, kCentralSignature);
                Put(directory, kZipVersion);
                Put(directory, kZipVersion);
                Put(directory, entry.flags);
                Put(directory, entry.method);
                Put(directory, kDosTime);
                Put(directory, kDosDate);
                Put(directory, entry.crc);
                Put(directory, entry.packed);
                Put(directory, entry.size);
                Put(directory, static_cast<uint16_t>(name.size()));
                // No extra field, comment, disk or attributes
                Put(directory, uint16_t{0});
                Put(directory, uint16_t{0});
                Put(directory, uint16_t{0});
                Put(directory, uint16_t{0});
                Put(directory, uint32_t{0});
                Put(directory, entry.offset);
                PutBytes(directory, AsBytes(name));
            }
            return directory;
        }

        Vector<uint8_t> EndRecord(size_t count, size_t directorySize, uint64_t directoryAt) {
            Vector<uint8_t> record;
            Put(record, kEndSignature);
            Put(record, uint16_t{0});
            Put(record, uint16_t{0});
            Put(record, static_cast<uint16_t>(count));
            Put(record, static_cast<uint16_t>(count));
            Put(record, static_cast<uint32_t>(directorySize));
            Put(record, static_cast<uint32_t>(directoryAt));
            Put(record, uint16_t{0});
            return record;
        }

        // --- the signature ---------------------------------------------------------------------------------

        void PutChunkDigest(Vector<uint8_t>& digests, Span<const uint8_t> chunk) {
            Vector<uint8_t> prefix;
            prefix.push_back(kChunkPrefix);
            Put(prefix, static_cast<uint32_t>(chunk.size()));
            Sha256Hasher hasher;
            hasher.Update(prefix);
            hasher.Update(chunk);
            const Sha256Digest digest = hasher.Finish();
            PutBytes(digests, {digest.data(), digest.size()});
        }

        /// The digest of v2 over the first @p entriesSize bytes of @p apk and then @p sections; no chunk crosses from one to the next
        std::expected<Sha256Digest, String> ContentDigest(const Path& apk, uint64_t entriesSize, Span<const Span<const uint8_t>> sections, Vector<uint8_t>& buffer,
                                                          FunctionRef<ExportOutcome()> checkpoint) {
            auto file = File::Open(apk.View(), FileMode::Read);
            if (!file) {
                return std::unexpected(file.error());
            }
            Vector<uint8_t> digests;
            buffer.resize(kChunkBytes);
            for (uint64_t left = entriesSize; left > 0;) {
                if (auto checked = checkpoint(); !checked) {
                    return std::unexpected(checked.error());
                }
                const size_t wanted = static_cast<size_t>(eastl::min<uint64_t>(left, kChunkBytes));
                const auto read = file->Read(buffer.data(), wanted);
                if (!read || *read != wanted) {
                    return std::unexpected(read ? Format("'{}' became shorter while it was signed", apk.View()) : read.error());
                }
                PutChunkDigest(digests, {buffer.data(), wanted});
                left -= wanted;
            }
            for (const Span<const uint8_t> section : sections) {
                for (size_t start = 0; start < section.size(); start += kChunkBytes) {
                    PutChunkDigest(digests, section.subspan(start, eastl::min(kChunkBytes, section.size() - start)));
                }
            }
            Vector<uint8_t> prefix;
            prefix.push_back(kDigestsPrefix);
            Put(prefix, static_cast<uint32_t>(digests.size() / sizeof(Sha256Digest)));
            Sha256Hasher hasher;
            hasher.Update(prefix);
            hasher.Update(digests);
            return hasher.Finish();
        }

        /// The parts as one value of the block: a length of 32 bits before them
        Vector<uint8_t> Prefixed(Span<const Span<const uint8_t>> parts) {
            size_t size = 0;
            for (const Span<const uint8_t> part : parts) {
                size += part.size();
            }
            Vector<uint8_t> value;
            Put(value, static_cast<uint32_t>(size));
            for (const Span<const uint8_t> part : parts) {
                PutBytes(value, part);
            }
            return value;
        }

        Vector<uint8_t> Prefixed(Span<const uint8_t> part) {
            const Span<const uint8_t> parts[] = {part};
            return Prefixed(parts);
        }

        std::expected<Vector<uint8_t>, String> SigningBlock(const Sha256Digest& digest, const ExportCertificate& certificate, ExportApkSigner sign) {
            Vector<uint8_t> algorithm;
            Put(algorithm, kSignatureAlgorithm);
            const Vector<uint8_t> digestValue = Prefixed({digest.data(), digest.size()});
            const Span<const uint8_t> digestParts[] = {algorithm, digestValue};
            const Vector<uint8_t> digests = Prefixed(Prefixed(digestParts));
            const Vector<uint8_t> certificates = Prefixed(Prefixed(certificate.der));
            // No additional attributes
            const Vector<uint8_t> attributes = Prefixed(Span<const uint8_t>());
            Vector<uint8_t> signedData = digests;
            PutBytes(signedData, certificates);
            PutBytes(signedData, attributes);

            const auto signature = sign(signedData);
            if (!signature) {
                return std::unexpected(signature.error());
            }
            const Vector<uint8_t> signatureValue = Prefixed(*signature);
            const Span<const uint8_t> signatureParts[] = {algorithm, signatureValue};
            const Vector<uint8_t> signatures = Prefixed(Prefixed(signatureParts));
            const Vector<uint8_t> signedValue = Prefixed(signedData);
            const Vector<uint8_t> publicKey = Prefixed(certificate.publicKeyInfo);
            const Span<const uint8_t> signerParts[] = {signedValue, signatures, publicKey};
            const Vector<uint8_t> value = Prefixed(Prefixed(signerParts));

            const uint64_t pairSize = sizeof(uint32_t) + value.size();
            // The size of the block leaves out its own first copy
            const uint64_t size = sizeof(uint64_t) + pairSize + sizeof(uint64_t) + kSigningBlockMagic.size();
            Vector<uint8_t> block;
            Put(block, size);
            Put(block, pairSize);
            Put(block, kSignatureBlockId);
            PutBytes(block, value);
            Put(block, size);
            PutBytes(block, AsBytes(kSigningBlockMagic));
            return block;
        }

        ExportOutcome WriteFileOfApk(const Path& apk, Span<const ExportApkEntry> entries, const ExportCertificate& certificate, ExportApkSigner sign, FunctionRef<ExportOutcome()> checkpoint) {
            Vector<uint8_t> buffer;
            Vector<Written> written;
            written.reserve(entries.size());
            uint64_t entriesSize = 0;
            {
                SDL_IOStream* const stream = OpenFileStream(apk.View(), FileMode::Write);
                if (stream == nullptr) {
                    return std::unexpected(WriteError(apk, SDL_GetError()));
                }
                const ScopeGuard close([stream] { SDL_CloseIO(stream); });
                Output out(stream, apk);
                Vector<uint8_t> deflateBuffer;
                for (const ExportApkEntry& entry : entries) {
                    const auto made = WriteEntry(entry, out, buffer, deflateBuffer, checkpoint);
                    if (!made) {
                        return std::unexpected(made.error());
                    }
                    written.push_back(*made);
                }
                entriesSize = out.At();
                if (!SDL_FlushIO(stream)) {
                    return std::unexpected(WriteError(apk, SDL_GetError()));
                }
            }
            const Vector<uint8_t> directory = CentralDirectory(entries, written);
            // Signed as if the block were not there: the end record then says the directory starts where the block will
            const Vector<uint8_t> unsignedEnd = EndRecord(written.size(), directory.size(), entriesSize);
            const Span<const uint8_t> sections[] = {directory, unsignedEnd};
            const auto digest = ContentDigest(apk, entriesSize, sections, buffer, checkpoint);
            if (!digest) {
                return std::unexpected(digest.error());
            }
            const auto block = SigningBlock(*digest, certificate, sign);
            if (!block) {
                return std::unexpected(block.error());
            }
            const uint64_t directoryAt = entriesSize + block->size();
            if (auto fits = CheckFits(directoryAt + directory.size()); !fits) {
                return fits;
            }
            auto file = File::Open(apk.View(), FileMode::Append);
            if (!file) {
                return std::unexpected(file.error());
            }
            const Vector<uint8_t> end = EndRecord(written.size(), directory.size(), directoryAt);
            const Vector<uint8_t>* const parts[] = {&*block, &directory, &end};
            for (const Vector<uint8_t>* const part : parts) {
                if (auto put = file->Write(part->data(), part->size()); !put) {
                    return std::unexpected(WriteError(apk, put.error()));
                }
            }
            if (auto closed = file->Close(); !closed) {
                return std::unexpected(WriteError(apk, closed.error()));
            }
            return {};
        }

    }  // namespace

    ExportOutcome WriteExportApk(const Path& apk, Span<const ExportApkEntry> entries, const ExportCertificate& certificate, ExportApkSigner sign, FunctionRef<ExportOutcome()> checkpoint) {
        if (entries.size() >= kMaxEntries) {
            return std::unexpected(Format("an APK holds fewer than {} files, not {}", kMaxEntries, entries.size()));
        }
        HashSet<StringView> names;
        for (const ExportApkEntry& entry : entries) {
            const StringView name(entry.name.data(), entry.name.size());
            if (auto checked = CheckName(name); !checked) {
                return checked;
            }
            if (!names.insert(name).second) {
                return std::unexpected(Format("the APK would hold {} twice", name));
            }
            // Refused before a byte of it is read
            if (!entry.file.Empty()) {
                if (const auto info = GetFileInfo(entry.file.View())) {
                    if (auto fits = CheckFits(info->size); !fits) {
                        return fits;
                    }
                }
            }
        }
        auto made = WriteFileOfApk(apk, entries, certificate, sign, checkpoint);
        if (!made) {
            // There is none when it could not be opened
            (void)RemoveFile(apk.View());
        }
        return made;
    }

}  // namespace BECore
