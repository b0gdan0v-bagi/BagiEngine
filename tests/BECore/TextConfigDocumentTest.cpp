// config/TextConfig.xml as a document of the doc_* methods: a copy of the shipped file is edited and read back by TextSettings.

#include <BECore/Config/ConfigManager.h>
#include <BECore/Control/ControlProperty.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Text/TextSettings.h>
#include <BECore/Widgets/ContentCheck.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <BECore/Widgets/ContentFindings.h>
#include <BECore/Widgets/XmlShapeDocumentSource.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kOpenPath = "config/TextConfig.xml";

        ContentAddress At(StringView path) {
            ContentAddress address;
            address.path = String(path);
            return address;
        }

        PropertyValue Number(int64_t value) {
            return PropertyValue(std::in_place_type<int64_t>, value);
        }

        Path ShippedFile() {
            return Path(__FILE__).Parent().Parent().Parent() / "config" / "TextConfig.xml";
        }

        TextSettings SettingsOf(StringView text) {
            auto config = XmlConfig::Create();
            EXPECT_TRUE(config.LoadFromString(String(text).c_str()));
            return TextSettings::FromConfig(config.GetRoot());
        }

        String Replaced(String text, StringView from, StringView to) {
            const size_t found = text.find(from.data(), 0, from.size());
            if (found == String::npos) {
                ADD_FAILURE() << "no '" << String(from).c_str() << "' in the text";
                return text;
            }
            text.replace(found, from.size(), to.data(), to.size());
            return text;
        }

    }  // namespace

    class TextConfigDocumentTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _root = TestTempDirectory("BagiEngineTextConfigDocumentTest");
            MakeEmptyDirectory(_root);
            MakeDirectory(_root / "assets");
            _original = ReadFile(ShippedFile());
        }

        void TearDown() override {
            RemoveDirectory(_root);
        }

        Path File() const {
            return _root / "config" / "TextConfig.xml";
        }

        /// The document over a file of @p text (the shipped one by default). Use through ASSERT_NO_FATAL_FAILURE
        void Start(StringView text = {}) {
            WriteFile(File(), text.empty() ? StringView(_original) : text);
            _fileSystem.AddContentRoot(_root);
            _fileSystem.Initialize();
            _source = MakeUnique<XmlShapeDocumentSource>(_fileSystem, _registry);
            const auto opened = _source->Open(kOpenPath);
            ASSERT_TRUE(opened.has_value());
            _document = *opened;
            ASSERT_NE(_document, nullptr);
        }

        String Snapshot(StringView path = {}) {
            String text;
            JsonWriter writer(text);
            const std::expected<void, ControlError> written = _document->WriteSnapshot(At(path), writer);
            return written ? text : String(written.error().code);
        }

        /// `<at>/<size>` for an insert that was taken, else the code of the refusal
        String Insert(StringView path, Optional<size_t> at, StringView json) {
            JsonTape tape;
            EXPECT_TRUE(tape.Parse(json).has_value());
            const std::expected<ListEditResult, ControlError> inserted = _document->ListInsert(At(path), at, {}, JsonView(tape, 0));
            return inserted ? Format("{}/{}", inserted->at, inserted->size) : String(inserted.error().code);
        }

        String Put(StringView path, StringView json) {
            JsonTape tape;
            EXPECT_TRUE(tape.Parse(json).has_value());
            const std::expected<bool, ControlError> put = _document->Put(At(path), JsonView(tape, 0));
            return put ? String(*put ? "changed" : "same") : String(put.error().code);
        }

        String SaveError() {
            const std::expected<Vector<String>, ControlError> saved = _document->Save();
            return saved ? String("saved") : Format("{}: {}", saved.error().code, saved.error().message);
        }

        /// The messages of `content_validate` for the document as it is
        String Findings() {
            ContentFindings findings;
            ContentCheckSources sources;
            EXPECT_TRUE(_document->Validate(sources, findings).has_value());
            String all;
            for (const ContentFinding& finding : findings.GetKept()) {
                all += finding.message;
                all += '\n';
            }
            return all;
        }

        Path _root;
        String _original;
        FileSystem _fileSystem;
        XmlShapeRegistry _registry;
        UniquePtr<XmlShapeDocumentSource> _source;
        ContentDocument* _document = nullptr;
    };

    TEST_F(TextConfigDocumentTest, TheShippedFileLoadsAndAnUneditedSaveWritesNothing) {
        ASSERT_NO_FATAL_FAILURE(Start());

        const String snapshot = Snapshot();
        EXPECT_NE(snapshot.find(R"("defaultFamily":"PT Sans")"), String::npos) << snapshot.c_str();
        EXPECT_EQ(Snapshot("families[0].name"), "\"PT Sans\"");
        EXPECT_EQ(Snapshot("families[1].faces"), R"([{"weight":400,"path":"assets/fonts/RussoOne-Regular.ttf"}])");
        EXPECT_EQ(Snapshot("families[2].baselineShift"), "\"0.15\"");
        EXPECT_EQ(Snapshot("families[3]"), "not_found");
        EXPECT_EQ(Snapshot("preload[4]"), R"({"name":"Numero Sign","from":8470,"to":8470})");
        EXPECT_EQ(Snapshot("preload[5]"), "not_found");
        EXPECT_TRUE(Findings().empty());

        const auto saved = _document->Save();
        ASSERT_TRUE(saved.has_value());
        EXPECT_EQ(ReadFile(File()), _original);
    }

    TEST_F(TextConfigDocumentTest, AFaceAddedToAFamilyIsReadByTheSettingsAndFoundByWeight) {
        ASSERT_NO_FATAL_FAILURE(Start());
        const TextSettings before = SettingsOf(_original);

        EXPECT_EQ(Insert("families[1].faces", {}, R"({"weight":700,"path":"assets/fonts/RussoOne-Bold.ttf"})"), "1/2");
        const auto saved = _document->Save();
        ASSERT_TRUE(saved.has_value());

        const String text = ReadFile(File());
        EXPECT_NE(text.find("A label names a face by family and weight"), String::npos);
        EXPECT_NE(text.find("Code points whose glyphs are drawn up front"), String::npos);
        const TextSettings after = SettingsOf(text);
        ASSERT_EQ(after.families.size(), before.families.size());
        EXPECT_EQ(after.families[1].faces.size(), 2u);
        EXPECT_EQ(after.families[0].faces.size(), before.families[0].faces.size());
        EXPECT_EQ(after.preload.size(), before.preload.size());
        EXPECT_EQ(after.pageSize, before.pageSize);
        EXPECT_EQ(after.defaultFont, before.defaultFont);
        EXPECT_EQ(after.ResolveFontPath("Russo One"_intern, 700), "assets/fonts/RussoOne-Bold.ttf"_intern);
        EXPECT_EQ(before.ResolveFontPath("Russo One"_intern, 700), "assets/fonts/RussoOne-Regular.ttf"_intern);
    }

    TEST_F(TextConfigDocumentTest, AFamilyPutWholeAndARangeChangedAreWrittenAndTheCommentsStay) {
        ASSERT_NO_FATAL_FAILURE(Start());

        EXPECT_EQ(Insert("families", {}, R"({"name":"Mono","faces":[{"weight":400,"path":"assets/fonts/Mono.ttf"}]})"), "3/4");
        EXPECT_EQ(Put("preload[4]", R"({"name":"Numero","from":8470,"to":8471})"), "changed");
        ASSERT_TRUE(_document->Set(At("pageSize"), Number(2048)).has_value());
        ASSERT_TRUE(_document->Save().has_value());

        const String text = ReadFile(File());
        EXPECT_NE(text.find("A label names a face by family and weight"), String::npos);
        EXPECT_NE(text.find("Code points whose glyphs are drawn up front"), String::npos);
        const TextSettings settings = SettingsOf(text);
        ASSERT_EQ(settings.families.size(), 4u);
        EXPECT_EQ(settings.families[3].name, "Mono"_intern);
        EXPECT_EQ(settings.preload.back().last, char32_t{8471});
        EXPECT_EQ(settings.pageSize, 2048u);
    }

    TEST_F(TextConfigDocumentTest, APageSizeOutsideTheClampedSpanIsOutOfRange) {
        ASSERT_NO_FATAL_FAILURE(Start());

        const auto tooSmall = _document->Set(At("pageSize"), Number(32));
        ASSERT_FALSE(tooSmall.has_value());
        EXPECT_EQ(tooSmall.error().code, "out_of_range");
        const auto tooBig = _document->Set(At("pageSize"), Number(9000));
        ASSERT_FALSE(tooBig.has_value());
        EXPECT_EQ(tooBig.error().code, "out_of_range");
        EXPECT_FALSE(_document->GetInfo().dirty);
    }

    TEST_F(TextConfigDocumentTest, TheCheckRefusesWhatTheReaderWouldSkipAndContentValidateSaysTheSame) {
        // A face of weight 0, a range from > to and two families of one name: a file the reader only warns about
        String text = Replaced(_original, R"(<face weight="700")", R"(<face weight="0")");
        text = Replaced(text, R"(<family name="Russo One">)", R"(<family name="PT Sans">)");
        text = Replaced(text, R"(from="160" to="255")", R"(from="300" to="255")");
        ASSERT_NO_FATAL_FAILURE(Start(text));

        const String findings = Findings();
        EXPECT_NE(findings.find("families[0].faces[1]: a face needs a weight of 1 to 1000"), String::npos) << findings.c_str();
        EXPECT_NE(findings.find("families[1]: the name 'PT Sans' is taken by families[0]"), String::npos) << findings.c_str();
        EXPECT_NE(findings.find("preload[1]: from 300 is past to 255"), String::npos) << findings.c_str();
        // A save with no edit writes nothing and asks nothing
        ASSERT_TRUE(_document->Set(At("pageSize"), Number(2048)).has_value());
        const String refused = SaveError();
        EXPECT_NE(refused.find("save_failed"), String::npos) << refused.c_str();
        EXPECT_NE(refused.find("a face needs a weight"), String::npos) << refused.c_str();
    }

    TEST_F(TextConfigDocumentTest, AFamilyWithNoFaceIsRefusedAtTheSave) {
        ASSERT_NO_FATAL_FAILURE(Start());

        EXPECT_EQ(Insert("families", {}, R"({"name":"Empty","faces":[]})"), "3/4");
        const String refused = SaveError();
        EXPECT_NE(refused.find("families[3]: a family needs a face"), String::npos) << refused.c_str();
        EXPECT_EQ(ReadFile(File()), _original);
        EXPECT_TRUE(_document->GetInfo().dirty);
    }

    TEST_F(TextConfigDocumentTest, AFallbackThatNamesNoFamilyIsRefused) {
        String text = Replaced(_original, R"(fallback="PT Sans, Lucide")", R"(fallback="PT Sans, Icons")");
        text = Replaced(text, R"(<family name="Russo One">)", R"(<family name="Russo One" fallback="Nobody" baselineShift="low">)");
        ASSERT_NO_FATAL_FAILURE(Start(text));

        const String findings = Findings();
        EXPECT_NE(findings.find("fallback: 'Icons' is no family of the table"), String::npos) << findings.c_str();
        EXPECT_NE(findings.find("families[1].fallback: 'Nobody' is no family of the table"), String::npos) << findings.c_str();
        EXPECT_NE(findings.find("families[1]: baselineShift 'low' is not a number"), String::npos) << findings.c_str();
        ASSERT_TRUE(_document->Set(At("pageSize"), Number(2048)).has_value());
        EXPECT_NE(SaveError().find("is no family of the table"), String::npos);
    }

    TEST_F(TextConfigDocumentTest, AChainThatWouldLoseAFontIsRefused) {
        // Russo One falls back to two more families: with the two of every text its chain is five fonts long
        String text = Replaced(_original, R"(<family name="Russo One">)", R"(<family name="Russo One" fallback="One,Two">)");
        text = Replaced(text, "</families>", R"(<family name="One"><face weight="400" path="one.ttf"/></family><family name="Two"><face weight="400" path="two.ttf"/></family></families>)");
        ASSERT_NO_FATAL_FAILURE(Start(text));

        const String findings = Findings();
        EXPECT_NE(findings.find("families[1]: its chain holds 5 fonts, at most 4"), String::npos) << findings.c_str();
        EXPECT_EQ(findings.find("families[0]"), String::npos) << findings.c_str();
    }

    TEST_F(TextConfigDocumentTest, EveryTextOfTheShippedFileFallsBackToCyrillicAndIcons) {
        const TextSettings settings = SettingsOf(_original);
        const auto files = [&settings](PoolString family, int weight) {
            const FontChainPaths chain = settings.ResolveFontChain({}, family, weight);
            Vector<PoolString> paths;
            for (size_t i = 0; i < chain.size; ++i) {
                paths.push_back(chain.fonts[i].path);
            }
            return paths;
        };

        EXPECT_EQ(files({}, 400), (Vector<PoolString>{"assets/fonts/PT_Sans-Web-Regular.ttf"_intern, "assets/fonts/lucide.ttf"_intern}));
        EXPECT_EQ(files({}, 700), (Vector<PoolString>{"assets/fonts/PT_Sans-Web-Bold.ttf"_intern, "assets/fonts/lucide.ttf"_intern}));
        EXPECT_EQ(files("Russo One"_intern, 700), (Vector<PoolString>{"assets/fonts/RussoOne-Regular.ttf"_intern, "assets/fonts/PT_Sans-Web-Bold.ttf"_intern, "assets/fonts/lucide.ttf"_intern}));
    }

}  // namespace BECore::Tests
