#include <BECore/ExportApkReader.h>
#include <BECore/ExportSignatureCheck.h>
#include <BECore/ExportWebCases.h>
#include <BECore/Utils/Sha256.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/Export/ExportApkFile.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kStandInSignature = "a stand-in signature";

        String Hex(const Sha256Digest& digest) {
            String text;
            for (const uint8_t byte : digest) {
                text += Format("{:02x}", byte);
            }
            return text;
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

        const ReadApk apk = ReadApkFile(ReadFileBytes(_apk));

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

            EXPECT_NE(ReadApkFile(changed).failure, "") << at;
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
        const ReadApk apk = ReadApkFile(ReadFileBytes(_apk));

        ASSERT_EQ(apk.failure, "");
        EXPECT_EQ(apk.certificate, key->GetCertificate().der);
        EXPECT_EQ(apk.publicKey, key->GetCertificate().publicKeyInfo);
        EXPECT_TRUE(SystemVerifies(apk.certificate, apk.signedData, apk.signature));
    }
#endif

}  // namespace BECore::Tests
