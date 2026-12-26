#include <BECore/ExportSignatureCheck.h>
#include <BECore/ExportWebCases.h>
#include <BECore/Utils/Sha256.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/Export/ExportApkFile.h>
#include <gtest/gtest.h>

#ifdef PLATFORM_MACOS
#include <zlib.h>
#endif

namespace BECore::Tests {

    namespace {

        constexpr size_t kEndRecordBytes = 22;
        constexpr size_t kMegabyte = 1024 * 1024;
        constexpr StringView kStandInSignature = "a stand-in signature";

        Span<const uint8_t> BytesOf(StringView text) {
            return {reinterpret_cast<const uint8_t*>(text.data()), text.size()};
        }

        Vector<uint8_t> CopyOf(Span<const uint8_t> data) {
            return Vector<uint8_t>(data.begin(), data.end());
        }

        String Hex(const Sha256Digest& digest) {
            String text;
            for (const uint8_t byte : digest) {
                text += Format("{:02x}", byte);
            }
            return text;
        }

        /// A little-endian number of @p size bytes at @p at; 0 past the end
        uint64_t Number(Span<const uint8_t> data, size_t at, size_t size) {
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

        void DigestChunks(Vector<uint8_t>& digests, Span<const uint8_t> section) {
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

        Vector<uint8_t> Content(Span<const uint8_t> packed, uint16_t method, size_t size) {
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
        ReadApk Read(const Vector<uint8_t>& data) {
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

        ExportApkEntry Entry(StringView name, StringView text) {
            return ExportApkEntry{.name = String(name.data(), name.size()), .bytes = CopyOf(BytesOf(text))};
        }

        class ExportApkFileTest : public ::testing::Test {
        protected:
            ExportApkFileTest() {
                _certificate.der = CopyOf(BytesOf("a stand-in certificate"));
                _certificate.publicKeyInfo = CopyOf(BytesOf("a stand-in public key"));
                // Data deflate cannot shrink, and more than a chunk of the digest
                uint32_t state = 1;
                for (size_t index = 0; index < 2 * kMegabyte + 12345; ++index) {
                    state = state * 1103515245 + 12345;
                    _library.push_back(static_cast<uint8_t>(state >> 16));
                }
                for (int line = 0; line < 100'000; ++line) {
                    _text += "a line that repeats\n";
                }
            }

            Vector<ExportApkEntry> Entries() const {
                const Path library = Path(_folder.PathOf("libgame.so"));
                WriteFile(library, {reinterpret_cast<const char*>(_library.data()), _library.size()});
                Vector<ExportApkEntry> entries;
                entries.push_back(Entry("AndroidManifest.xml", "<manifest/>"));
                entries.push_back(Entry("resources.arsc", "table"));
                entries.push_back(Entry("res/mipmap-mdpi/ic_launcher.png", "picture"));
                entries.push_back(Entry("assets/text.xml", {_text.data(), _text.size()}));
                entries.push_back(Entry("assets/empty.txt", ""));
                entries.push_back(Entry("assets/ün/ïcode name.json", "{}{}{}{}{}{}{}{}"));
                entries.push_back(Entry("classes.dex", "dex"));
                entries.push_back(ExportApkEntry{.name = "lib/arm64-v8a/libgame.so", .file = library});
                return entries;
            }

            ExportOutcome Write(Span<const ExportApkEntry> entries) {
                const auto sign = [](Span<const uint8_t>) -> std::expected<Vector<uint8_t>, String> { return CopyOf(BytesOf(kStandInSignature)); };
                const auto checkpoint = [] { return ExportOutcome{}; };
                return WriteExportApk(_apk, entries, _certificate, sign, checkpoint);
            }

            TestTempFolder _folder{"export_apk"};
            Path _apk{Path(_folder.PathOf("game.apk"))};
            ExportCertificate _certificate;
            Vector<uint8_t> _library;
            String _text;
        };

    }  // namespace

    TEST_F(ExportApkFileTest, ASharedCaseGivesTheBytesTheScriptWrites) {
        const String text = ReadFile(Path(__FILE__).Parent().Parent().Parent() / "tools" / "export" / "tests" / "android_apk_cases.json");
        JsonTape tape;
        ASSERT_TRUE(tape.Parse(text).has_value());
        for (const JsonView testCase : JsonView(tape, 0).Items()) {
            const String name = CaseText(testCase, "name");
            SCOPED_TRACE(name.c_str());
            _certificate.der = CopyOf(BytesOf({CaseText(testCase, "certificate")}));
            _certificate.publicKeyInfo = CopyOf(BytesOf({CaseText(testCase, "publicKeyInfo")}));
            const String signature = CaseText(testCase, "signature");
            Vector<ExportApkEntry> entries;
            for (const JsonView item : testCase.Find("entries")->Items()) {
                String content;
                const String piece = CaseText(item, "text");
                const uint64_t repeat = item.Find("repeat") ? item.Find("repeat")->AsUint64().value_or(0) : 1;
                for (uint64_t index = 0; index < repeat; ++index) {
                    content += piece;
                }
                ExportApkEntry& entry = entries.push_back();
                entry.name = CaseText(item, "name");
                // What is large comes from a file, so both sources are held to the same bytes
                if (repeat > 1) {
                    entry.file = Path(_folder.PathOf("source")) / Format("{}", entries.size());
                    WriteFile(entry.file, {content.data(), content.size()});
                } else {
                    entry.bytes = CopyOf(BytesOf({content.data(), content.size()}));
                }
            }
            const auto sign = [&signature](Span<const uint8_t>) -> std::expected<Vector<uint8_t>, String> { return CopyOf(BytesOf({signature.data(), signature.size()})); };
            const auto checkpoint = [] { return ExportOutcome{}; };

            const auto written = WriteExportApk(_apk, entries, _certificate, sign, checkpoint);

            ASSERT_TRUE(written.has_value()) << written.error().c_str();
            const Vector<uint8_t> apk = ReadFileBytes(_apk);
            const String expected = CaseText(testCase, "sha256");
            EXPECT_EQ(Hex(Sha256(apk)), expected);
        }
    }

    TEST_F(ExportApkFileTest, EveryEntryReadsBackAndAStoredOneIsAligned) {
        const auto written = Write(Entries());
        ASSERT_TRUE(written.has_value()) << written.error().c_str();

        const ReadApk apk = Read(ReadFileBytes(_apk));

        ASSERT_EQ(apk.failure, "");
        ASSERT_EQ(apk.entries.size(), 8u);
        EXPECT_EQ(apk.certificate, _certificate.der);
        EXPECT_EQ(apk.publicKey, _certificate.publicKeyInfo);
        EXPECT_EQ(apk.signature, CopyOf(BytesOf(kStandInSignature)));
        for (const ReadEntry& entry : apk.entries) {
            const bool library = entry.name == "lib/arm64-v8a/libgame.so";
            const bool alwaysStored = library || entry.name == "resources.arsc" || entry.name == "res/mipmap-mdpi/ic_launcher.png";
#ifdef PLATFORM_MACOS
            EXPECT_EQ(entry.method, alwaysStored ? 0 : 8) << entry.name.c_str();
#endif
            if (entry.method == 0) {
                EXPECT_EQ(entry.dataAt % (library ? 16u * 1024 : 4u), 0u) << entry.name.c_str();
            }
            // 1981-01-01: the same content is the same APK
            EXPECT_EQ(entry.date, 0x0221) << entry.name.c_str();
        }
        EXPECT_EQ(apk.entries[7].content, _library);
#ifdef PLATFORM_MACOS
        EXPECT_EQ(apk.entries[3].content, CopyOf(BytesOf({_text.data(), _text.size()})));
        EXPECT_LT(apk.entries[3].packed, _text.size() / 10);
#endif
    }

    TEST_F(ExportApkFileTest, AChangedByteBreaksTheSignature) {
        const auto written = Write(Entries());
        ASSERT_TRUE(written.has_value()) << written.error().c_str();
        const Vector<uint8_t> apk = ReadFileBytes(_apk);

        // In the first chunk, in the second, and in the directory
        for (const size_t at : {size_t{40}, kMegabyte + 7, apk.size() - 30}) {
            Vector<uint8_t> changed = apk;
            changed[at] ^= 1;

            EXPECT_NE(Read(changed).failure, "") << at;
        }
    }

    TEST_F(ExportApkFileTest, ANameThatWouldLeadElsewhereIsRefused) {
        const String longName(70'000, 'x');
        const StringView names[] = {"", "/absolute", "a//b", "folder/", "../up", "a/./b", "a\\b", StringView("nul\0", 4), {longName.data(), longName.size()}, "\xff", "half \xc3"};
        for (const StringView name : names) {
            const Vector<ExportApkEntry> entries{Entry(name, "")};

            const auto written = Write(entries);

            ASSERT_FALSE(written.has_value()) << name.size();
            EXPECT_NE(written.error().find("cannot take a file named"), String::npos) << written.error().c_str();
            EXPECT_FALSE(PathExists(_apk));
        }
        const Vector<ExportApkEntry> fine{Entry("assets/\xef\xbf\xbd.txt", "")};
        const auto written = Write(fine);
        EXPECT_TRUE(written.has_value()) << written.error().c_str();
    }

    TEST_F(ExportApkFileTest, ARepeatedNameAndTooManyEntriesAreRefused) {
        const Vector<ExportApkEntry> twice{Entry("a.txt", "1"), Entry("a.txt", "2")};
        Vector<ExportApkEntry> many;
        for (int index = 0; index < 0xFFFF; ++index) {
            many.push_back(Entry(Format("{}", index).c_str(), ""));
        }

        const auto repeated = Write(twice);
        const auto full = Write(many);

        ASSERT_FALSE(repeated.has_value());
        EXPECT_NE(repeated.error().find("a.txt twice"), String::npos) << repeated.error().c_str();
        ASSERT_FALSE(full.has_value());
        EXPECT_NE(full.error().find("fewer than"), String::npos) << full.error().c_str();
        EXPECT_FALSE(PathExists(_apk));
    }

// Windows would fill the file that other systems only give a size
#ifndef PLATFORM_WINDOWS
    TEST_F(ExportApkFileTest, AFileThatWouldNeedZip64IsRefused) {
        const Path large = Path(_folder.PathOf("large.so"));
        WriteFile(large, "");
        ResizeFile(large, 0xFFFFFFFFull);
        const Vector<ExportApkEntry> entries{ExportApkEntry{.name = "large.so", .file = large}};

        const auto written = Write(entries);

        ASSERT_FALSE(written.has_value());
        EXPECT_NE(written.error().find("4 GB"), String::npos) << written.error().c_str();
        EXPECT_FALSE(PathExists(_apk));
    }
#endif

    TEST_F(ExportApkFileTest, AFailureOrACancelLeavesNoApk) {
        const Vector<ExportApkEntry> gone{Entry("a", "1"), ExportApkEntry{.name = "b", .file = Path(_folder.PathOf("gone"))}};
        const Vector<ExportApkEntry> entries = Entries();
        const auto sign = [](Span<const uint8_t>) -> std::expected<Vector<uint8_t>, String> { return std::unexpected(String("no signature")); };
        const auto checkpoint = [] { return ExportOutcome{}; };

        const auto missing = Write(gone);
        EXPECT_FALSE(missing.has_value());
        EXPECT_FALSE(PathExists(_apk));

        const auto unsigned_ = WriteExportApk(_apk, entries, _certificate, sign, checkpoint);
        ASSERT_FALSE(unsigned_.has_value());
        EXPECT_EQ(unsigned_.error(), "no signature");
        EXPECT_FALSE(PathExists(_apk));

        // At the first piece of the writing, and at a piece read back for the digest
        for (const int allowed : {0, 11}) {
            int asked = 0;
            const auto cancel = [&asked, allowed]() -> ExportOutcome {
                if (asked++ < allowed) {
                    return {};
                }
                return std::unexpected(String("cancelled"));
            };
            const auto good = [](Span<const uint8_t>) -> std::expected<Vector<uint8_t>, String> {
                ADD_FAILURE() << "signed what was given up";
                return Vector<uint8_t>{};
            };

            const auto given = WriteExportApk(_apk, entries, _certificate, good, cancel);

            ASSERT_FALSE(given.has_value()) << allowed;
            EXPECT_EQ(given.error(), "cancelled");
            EXPECT_FALSE(PathExists(_apk)) << allowed;
        }
    }

#ifdef PLATFORM_MACOS
    TEST_F(ExportApkFileTest, ThePersonsKindOfKeySignsIt) {
        const Path keys = Path(_folder.PathOf("keys"));
        const auto made = MakeExportSigningKey(keys);
        ASSERT_TRUE(made.has_value()) << made.error().c_str();
        const auto key = ExportSigningKey::Load(keys);
        ASSERT_TRUE(key.has_value()) << key.error().c_str();
        const auto sign = [&key](Span<const uint8_t> data) { return key->Sign(data); };
        const auto checkpoint = [] { return ExportOutcome{}; };

        const auto written = WriteExportApk(_apk, Entries(), key->GetCertificate(), sign, checkpoint);
        ASSERT_TRUE(written.has_value()) << written.error().c_str();
        const ReadApk apk = Read(ReadFileBytes(_apk));

        ASSERT_EQ(apk.failure, "");
        EXPECT_EQ(apk.certificate, key->GetCertificate().der);
        EXPECT_EQ(apk.publicKey, key->GetCertificate().publicKeyInfo);
        EXPECT_TRUE(SystemVerifies(apk.certificate, apk.signedData, apk.signature));
    }
#endif

}  // namespace BECore::Tests
