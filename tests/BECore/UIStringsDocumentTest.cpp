// config/UIStrings.xml as a document of the doc_* methods: copies of the shipped tables are edited and read back by UIStrings::LoadFromXml.

#include <BECore/Config/ConfigManager.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/UI/UIStrings.h>
#include <BECore/UI/UIVars.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <BECore/Widgets/XmlShapeDocumentSource.h>
#include <Common/ContentDocumentFixture.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kOpenPath = "config/UIStrings.xml";

        constexpr StringView kSmall = R"(<?xml version="1.0"?>
<!-- the words of the test -->
<UIStrings default="en">
  <language id="en">
    <string key="menu.start" text="Start" />
    <string key="menu.quit" text="Quit" />
  </language>
</UIStrings>
)";

        Path ToolFile(StringView tool) {
            return Path(__FILE__).Parent().Parent().Parent() / "tools" / tool / "config" / "UIStrings.xml";
        }

        /// What UIStrings loads from @p text, with the problems it names
        struct Loaded {
            UIStrings table;
            Vector<String> problems;
        };

        UniquePtr<Loaded> Load(StringView text) {
            auto loaded = MakeUnique<Loaded>();
            auto config = XmlConfig::Create();
            EXPECT_TRUE(config.LoadFromString(String(text).c_str()));
            loaded->problems = loaded->table.LoadFromXml(config.GetRoot());
            return loaded;
        }

        /// The text of @p key in @p language, "<none>" when the language has none; the language is made the default so that no fallback hides a gap
        String TextIn(UIStrings& table, StringView language, StringView key) {
            const PoolString id = PoolString::Intern(language);
            table.SetDefaultLanguage(id);
            table.SetLanguage(id);
            const Optional<StringView> found = table.Find(key);
            return found ? String(*found) : String("<none>");
        }

    }  // namespace

    class UIStringsDocumentTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _root = TestTempDirectory("BagiEngineUIStringsDocumentTest");
            MakeEmptyDirectory(_root);
            MakeDirectory(_root / "assets");
        }

        void TearDown() override {
            RemoveDirectory(_root);
        }

        Path File() const {
            return _root / "config" / "UIStrings.xml";
        }

        /// The document over a file of @p text. Use through ASSERT_NO_FATAL_FAILURE
        void Start(StringView text) {
            WriteFile(File(), text);
            _fileSystem.AddContentRoot(_root);
            _fileSystem.Initialize();
            _source = MakeUnique<XmlShapeDocumentSource>(_fileSystem, _registry);
            const auto opened = _source->Open(kOpenPath);
            ASSERT_TRUE(opened.has_value());
            _document = *opened;
            ASSERT_NE(_document, nullptr);
            _original = String(text);
        }

        /// Every string the document holds is in the table that UIStrings loads from the same text, and the languages and the default are the same
        void ExpectSnapshotIsWhatIsLoaded() {
            const UniquePtr<Loaded> loaded = Load(ReadFile(File()));
            EXPECT_TRUE(loaded->problems.empty()) << (loaded->problems.empty() ? "" : loaded->problems[0].c_str());
            // Before TextIn(), which makes each language the default in turn
            EXPECT_EQ(Read(*_document, "default"), Format("\"{}\"", String(loaded->table.GetDefaultLanguage().ToStringView())));
            for (size_t language = 0;; ++language) {
                const String id = Read(*_document, Format("languages[{}].id", language));
                if (id == "not_found") {
                    EXPECT_EQ(loaded->table.GetLanguages().size(), language);
                    break;
                }
                const String bare = id.substr(1, id.size() - 2);
                for (size_t string = 0;; ++string) {
                    const String key = Read(*_document, Format("languages[{}].strings[{}].key", language, string));
                    if (key == "not_found") {
                        break;
                    }
                    const String text = Read(*_document, Format("languages[{}].strings[{}].text", language, string));
                    EXPECT_EQ(TextIn(loaded->table, bare, key.substr(1, key.size() - 2)), text.substr(1, text.size() - 2)) << bare.c_str() << " " << key.c_str();
                }
            }
        }

        Path _root;
        String _original;
        FileSystem _fileSystem;
        XmlShapeRegistry _registry;
        UniquePtr<XmlShapeDocumentSource> _source;
        ContentDocument* _document = nullptr;
    };

    TEST_F(UIStringsDocumentTest, TheStressTableIsReadAsUIStringsReadsItAndAnUneditedSaveWritesNothing) {
        ASSERT_NO_FATAL_FAILURE(Start(ReadFile(ToolFile("stress"))));

        ExpectSnapshotIsWhatIsLoaded();
        EXPECT_TRUE(Findings(*_document).empty());
        EXPECT_TRUE(Save(*_document).empty());
        EXPECT_EQ(ReadFile(File()), _original);
    }

    TEST_F(UIStringsDocumentTest, TheDemoTableWithTwoLanguagesIsReadAsUIStringsReadsIt) {
        ASSERT_NO_FATAL_FAILURE(Start(ReadFile(ToolFile("demo"))));

        ExpectSnapshotIsWhatIsLoaded();
        EXPECT_EQ(Read(*_document, "languages[1].id"), "\"ru\"");
        EXPECT_TRUE(Findings(*_document).empty());
    }

    TEST_F(UIStringsDocumentTest, AStringAddedAtTheEndAndAtTheHeadIsReadBackAndTheLeadingCommentStays) {
        ASSERT_NO_FATAL_FAILURE(Start(kSmall));

        EXPECT_EQ(InsertValue(*_document, "languages[0].strings", {}, R"({"key":"menu.play","text":"Play"})"), "2 of 3");
        EXPECT_EQ(InsertValue(*_document, "languages[0].strings", 0, R"({"key":"menu.first","text":"First"})"), "0 of 4");
        const Vector<String> notes = Save(*_document);
        ASSERT_EQ(notes.size(), 1u);
        EXPECT_NE(notes[0].find("starts again"), String::npos) << notes[0].c_str();

        const String text = ReadFile(File());
        EXPECT_NE(text.find("<!-- the words of the test -->"), String::npos);
        UniquePtr<Loaded> loaded = Load(text);
        EXPECT_TRUE(loaded->problems.empty());
        EXPECT_EQ(TextIn(loaded->table, "en", "menu.play"), "Play");
        EXPECT_EQ(TextIn(loaded->table, "en", "menu.first"), "First");
        EXPECT_EQ(TextIn(loaded->table, "en", "menu.start"), "Start");
        EXPECT_LT(text.find("menu.first"), text.find("menu.start"));
        EXPECT_GT(text.find("menu.play"), text.find("menu.quit"));
    }

    TEST_F(UIStringsDocumentTest, ASecondLanguageAddedWholeBecomesTheDefaultWhenDefaultIsSet) {
        ASSERT_NO_FATAL_FAILURE(Start(kSmall));

        EXPECT_EQ(InsertValue(*_document, "languages", {}, R"({"id":"ru","strings":[{"key":"menu.start","text":"Начать"},{"key":"menu.quit","text":"Выход"}]})"), "1 of 2");
        ASSERT_TRUE(_document->Set(At("default"), Text("ru")).has_value());
        Save(*_document);

        UniquePtr<Loaded> loaded = Load(ReadFile(File()));
        EXPECT_TRUE(loaded->problems.empty());
        EXPECT_EQ(loaded->table.GetLanguages().size(), 2u);
        EXPECT_EQ(TextIn(loaded->table, "ru", "menu.quit"), "Выход");
        EXPECT_EQ(Read(*_document, "default"), "\"ru\"");
        ExpectSnapshotIsWhatIsLoaded();
    }

    TEST_F(UIStringsDocumentTest, ARemovedStringIsGoneFromTheFileAndAnEmptyTextIsATranslationButAMissingOneIsNot) {
        ASSERT_NO_FATAL_FAILURE(Start(kSmall));

        EXPECT_EQ(_document->ListRemove(At("languages[0].strings"), 0)->size, 1u);
        EXPECT_EQ(InsertValue(*_document, "languages[0].strings", {}, R"({"key":"empty","text":""})"), "1 of 2");
        EXPECT_EQ(InsertValue(*_document, "languages[0].strings", {}, R"({"key":"gap"})"), "2 of 3");
        EXPECT_EQ(Read(*_document, "languages[0].strings[1].text"), "\"\"");
        EXPECT_EQ(Read(*_document, "languages[0].strings[2].text"), "not_found");
        Save(*_document);

        UniquePtr<Loaded> loaded = Load(ReadFile(File()));
        EXPECT_EQ(TextIn(loaded->table, "en", "menu.start"), "<none>");
        EXPECT_EQ(TextIn(loaded->table, "en", "empty"), "");
        EXPECT_EQ(TextIn(loaded->table, "en", "gap"), "<none>");
    }

    TEST_F(UIStringsDocumentTest, APluralFormWrittenToTheDocumentIsReadBackByUIStrings) {
        ASSERT_NO_FATAL_FAILURE(Start(kSmall));

        EXPECT_EQ(InsertValue(*_document, "languages[0].strings", {}, R"({"key":"points","one":"{n} point"})"), "2 of 3");
        ASSERT_TRUE(_document->Set(At("languages[0].strings[2].other"), Text("{n} points")).has_value());
        EXPECT_EQ(Read(*_document, "languages[0].strings[2].one"), "\"{n} point\"");
        EXPECT_TRUE(Findings(*_document).empty()) << Findings(*_document).c_str();
        Save(*_document);

        UniquePtr<Loaded> loaded = Load(ReadFile(File()));
        EXPECT_TRUE(loaded->problems.empty());
        UIVars vars;
        vars.Set("n"_intern, "1");
        EXPECT_EQ(loaded->table.Resolve("{#points|n}", vars), "{n} point");
        vars.Set("n"_intern, "2");
        EXPECT_EQ(loaded->table.Resolve("{#points|n}", vars), "{n} points");
    }

    TEST_F(UIStringsDocumentTest, ASaveIsRefusedForAStringWithATextAndAForm) {
        ASSERT_NO_FATAL_FAILURE(Start(kSmall));

        ASSERT_TRUE(_document->Set(At("languages[0].strings[0].one"), Text("Start")).has_value());

        const String refused = SaveError(*_document);
        EXPECT_NE(refused.find("'menu.start' has both a text and forms"), String::npos) << refused.c_str();
        EXPECT_EQ(ReadFile(File()), String(kSmall));
    }

    TEST_F(UIStringsDocumentTest, TheCheckRefusesWhatUIStringsWouldSkipAndContentValidateSaysTheSame) {
        constexpr StringView kBad = R"(<UIStrings default="de">
  <language id="en">
    <string key="" text="empty" />
    <string key="a}b" text="brace" />
    <string key="twice" text="1" />
    <string key="twice" text="2" />
  </language>
  <language id="en" />
</UIStrings>
)";
        ASSERT_NO_FATAL_FAILURE(Start(kBad));

        const String findings = Findings(*_document);
        EXPECT_NE(findings.find("languages[0].strings[0]: the key is empty or holds"), String::npos) << findings.c_str();
        EXPECT_NE(findings.find("languages[0].strings[1]: the key is empty or holds"), String::npos) << findings.c_str();
        EXPECT_NE(findings.find("languages[0].strings[3]: the key 'twice' is set twice"), String::npos) << findings.c_str();
        EXPECT_NE(findings.find("languages[1]: the id 'en' is taken by languages[0]"), String::npos) << findings.c_str();
        EXPECT_NE(findings.find("default: 'de' names no language"), String::npos) << findings.c_str();
        ASSERT_TRUE(_document->Set(At("languages[0].strings[2].text"), Text("3")).has_value());
        const String refused = SaveError(*_document);
        EXPECT_NE(refused.find("save_failed"), String::npos) << refused.c_str();
        EXPECT_EQ(ReadFile(File()), String(kBad));
    }

    TEST_F(UIStringsDocumentTest, AnElementWithNoKeyOrAnEmptyIdIsRefusedAtTheInsert) {
        ASSERT_NO_FATAL_FAILURE(Start(kSmall));

        EXPECT_EQ(InsertValue(*_document, "languages[0].strings", {}, R"({"text":"no key"})"), "not_found");
        EXPECT_EQ(InsertValue(*_document, "languages[0].strings", {}, R"({"key":"k","colour":1})"), "not_found");
        EXPECT_EQ(InsertValue(*_document, "languages", {}, R"({"strings":[]})"), "not_found");
        EXPECT_FALSE(_document->GetInfo().dirty);
    }

}  // namespace BECore::Tests
