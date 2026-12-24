// The check of a string table: the gaps FindUIStringGaps finds, UIStrings::FindGaps over a loaded table, and the warnings of content_validate of `config:UIStrings`.

#include <BECore/Config/ConfigManager.h>
#include <BECore/Control/ControlProperty.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/UI/UIStringGaps.h>
#include <BECore/UI/UIStrings.h>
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

        /// `points` has every form of en, and in ru only two; `menu.quit` is in en alone
        constexpr StringView kGapped = R"(<?xml version="1.0"?>
<UIStrings default="en">
  <language id="en">
    <string key="menu.quit" text="Quit" />
    <string key="points" one="{n} point" other="{n} points" />
  </language>
  <language id="ru">
    <string key="points" one="{n} очко" other="{n} очка" />
  </language>
</UIStrings>
)";

        Vector<String> Messages(const Vector<UIStringGap>& gaps) {
            Vector<String> messages;
            for (const UIStringGap& gap : gaps) {
                messages.push_back(gap.message);
            }
            return messages;
        }

        Vector<String> GapsOf(StringView xml) {
            auto config = XmlConfig::Create();
            EXPECT_TRUE(config.LoadFromString(String(xml).c_str()));
            UIStrings table;
            (void)table.LoadFromXml(config.GetRoot());
            return Messages(table.FindGaps());
        }

        Path ToolFile(StringView tool) {
            return Path(__FILE__).Parent().Parent().Parent() / "tools" / tool / "config" / "UIStrings.xml";
        }

    }  // namespace

    class UIStringGapsTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }
    };

    TEST_F(UIStringGapsTest, AKeyALanguageLacksAndTheFormsItsRulesAskForAreGaps) {
        const Vector<String> expected{"ru: the string 'menu.quit' is missing", "ru: the string 'points' lacks few, many"};

        EXPECT_EQ(GapsOf(kGapped), expected);
    }

    TEST_F(UIStringGapsTest, APlainTextIsEnoughWhereTheRulesHaveOneFormOnly) {
        const Vector<String> gaps = GapsOf(R"(<UIStrings>
  <language id="en"><string key="points" one="{n} point" other="{n} points"/></language>
  <language id="ja"><string key="points" text="{n}点"/></language>
  <language id="ru"><string key="points" text="Очки: {n}"/></language>
</UIStrings>)");

        EXPECT_EQ(gaps, (Vector<String>{"ru: the string 'points' lacks one, few, many"}));
    }

    TEST_F(UIStringGapsTest, ALanguageWithUnknownRulesIsAGapOnceTheTableHasForms) {
        constexpr StringView kPlain = R"(<UIStrings>
  <language id="en"><string key="start" text="Start"/></language>
  <language id="xx"><string key="start" text="Xx"/></language>
</UIStrings>)";
        EXPECT_TRUE(GapsOf(kPlain).empty());

        const Vector<String> gaps = GapsOf(R"(<UIStrings>
  <language id="en"><string key="points" one="{n} point" other="{n} points"/></language>
  <language id="xx"><string key="points" text="{n}"/></language>
</UIStrings>)");
        EXPECT_EQ(gaps, (Vector<String>{"xx: the plural rules of the language are unknown, and the table has forms"}));
    }

    TEST_F(UIStringGapsTest, ACompletePluralTableHasNoGap) {
        EXPECT_TRUE(GapsOf(R"(<UIStrings>
  <language id="en"><string key="points" one="1" other="n"/></language>
  <language id="ru"><string key="points" one="1" few="2" many="5" other="1.5"/></language>
</UIStrings>)")
                        .empty());
    }

    TEST_F(UIStringGapsTest, TheGapsPointAtWhatLacksThem) {
        const Vector<StringView> languages{"en", "ru"};
        const Vector<UIStringGapSource> strings{
            {.language = 1, .key = "points", .hasText = true},
            {.language = 0, .key = "points", .forms = UIPlural::Bit(UIPluralCategory::One) | UIPlural::Bit(UIPluralCategory::Other)},
            {.language = 0, .key = "empty"},
            // A second string of one key and language does not count
            {.language = 1, .key = "points", .forms = UIPlural::Bit(UIPluralCategory::Few)},
        };

        const Vector<UIStringGap> gaps = FindUIStringGaps(languages, strings);

        ASSERT_EQ(gaps.size(), 1u);
        EXPECT_EQ(gaps[0].kind, UIStringGapKind::MissingForms);
        EXPECT_EQ(gaps[0].language, 1u);
        EXPECT_EQ(gaps[0].source, Optional<size_t>(0));
        EXPECT_EQ(gaps[0].key, "points");
    }

    TEST_F(UIStringGapsTest, TheShippedTablesHaveNoGap) {
        for (const StringView tool : {StringView("demo"), StringView("stress")}) {
            EXPECT_TRUE(GapsOf(ReadFile(ToolFile(tool))).empty()) << String(tool).c_str();
        }
    }

    /// `content_validate` of the document `config:UIStrings` over a file of its own
    class UIStringGapsDocumentTest : public UIStringGapsTest {
    protected:
        void SetUp() override {
            _root = TestTempDirectory("BagiEngineUIStringGapsTest");
            MakeEmptyDirectory(_root);
            MakeDirectory(_root / "assets");
            WriteFile(_root / "config" / "UIStrings.xml", kGapped);
            _fileSystem.AddContentRoot(_root);
            _fileSystem.Initialize();
            _source = MakeUnique<XmlShapeDocumentSource>(_fileSystem, _registry);
            const auto opened = _source->Open("config/UIStrings.xml");
            ASSERT_TRUE(opened.has_value());
            _document = *opened;
            ASSERT_NE(_document, nullptr);
        }

        void TearDown() override {
            RemoveDirectory(_root);
        }

        /// `<severity> <field> | <message>` of each finding
        Vector<String> Validate() {
            ContentFindings findings;
            const ContentCheckSources sources;
            EXPECT_TRUE(_document->Validate(sources, findings).has_value());
            EXPECT_EQ(findings.GetErrorCount(), 0u);
            Vector<String> lines;
            for (const ContentFinding& finding : findings.GetKept()) {
                EXPECT_EQ(finding.kind, ContentFindingKind::Reference);
                EXPECT_EQ(finding.severity, ContentSeverity::Warning);
                lines.push_back(Format("{} | {}", finding.field, finding.message));
            }
            return lines;
        }

        Path _root;
        FileSystem _fileSystem;
        XmlShapeRegistry _registry;
        UniquePtr<XmlShapeDocumentSource> _source;
        ContentDocument* _document = nullptr;
    };

    TEST_F(UIStringGapsDocumentTest, ContentValidateWarnsAtTheStringOrAtTheLanguageThatLacksOne) {
        const Vector<String> expected{"languages[1] | ru: the string 'menu.quit' is missing", "languages[1].strings[0] | ru: the string 'points' lacks few, many"};

        EXPECT_EQ(Validate(), expected);
    }

    TEST_F(UIStringGapsDocumentTest, AnUnsavedEditIsCheckedAndAGapDoesNotRefuseASave) {
        ContentAddress address;
        address.path = "languages[1].strings[0].few";
        ASSERT_TRUE(_document->Set(address, PropertyValue(std::in_place_type<String>, "{n} очка")).has_value());

        EXPECT_EQ(Validate(), (Vector<String>{"languages[1] | ru: the string 'menu.quit' is missing", "languages[1].strings[0] | ru: the string 'points' lacks many"}));
        EXPECT_TRUE(_document->Save().has_value());
    }

}  // namespace BECore::Tests
