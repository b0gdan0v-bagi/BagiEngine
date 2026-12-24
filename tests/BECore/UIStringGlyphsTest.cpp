// The strings of a table that cannot be drawn: TextCoverage, FindUIStringGlyphProblem and the check of `config:UIStrings`.

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ConfigNames.h>
#include <BECore/Control/ControlProperty.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Text/TextCoverage.h>
#include <BECore/UI/UIStringGlyphs.h>
#include <BECore/Widgets/ContentCheck.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <BECore/Widgets/ContentFindings.h>
#include <BECore/Widgets/XmlShapeDocumentSource.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/TextTestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kTable = R"(<?xml version="1.0"?>
<UIStrings default="en">
  <language id="en">
    <string key="menu.start" text="Start" />
    <string key="points" one="{n} point" other="{n} points" />
  </language>
</UIStrings>
)";

        TextSettings ShippedSettings() {
            return TextSettings::FromConfig(CoreManager::GetConfigManager().GetConfig(ConfigNames::text));
        }

        /// The problem of the string "key" of the language "xx", empty when there is none
        String Problem(const TextCoverage& coverage, StringView text) {
            return FindUIStringGlyphProblem(coverage, "xx", "key", text).value_or(String{});
        }

        Path ToolFile(StringView tool) {
            return Path(__FILE__).Parent().Parent().Parent() / "tools" / tool / "config" / "UIStrings.xml";
        }

    }  // namespace

    class UIStringGlyphsTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }
    };

    TEST_F(UIStringGlyphsTest, AScriptThatNeedsShapingIsRefusedByNameWithItsFirstCodePoint) {
        const TextCoverage coverage(ShippedSettings());

        EXPECT_EQ(Problem(coverage, "a \u0645\u0631"), "xx: the string 'key' holds Arabic (U+0645), which needs shaping that the engine does not do");
        EXPECT_NE(Problem(coverage, "\u05E9").find("Hebrew (U+05E9)"), String::npos);
        EXPECT_NE(Problem(coverage, "\u0E01").find("Thai (U+0E01)"), String::npos);
        EXPECT_NE(Problem(coverage, "\u0928").find("Devanagari (U+0928)"), String::npos);
        EXPECT_NE(Problem(coverage, "a\u202Eb").find("a bidirectional control (U+202E)"), String::npos);
        // The script wins over a character before it that no font has
        EXPECT_NE(Problem(coverage, "\u4E2D\uFE8D").find("Arabic (U+FE8D)"), String::npos);
        EXPECT_TRUE(FindShapingScript(U'\uFEFF').empty());
        EXPECT_TRUE(FindShapingScript(U'\u0400').empty());
    }

    TEST_F(UIStringGlyphsTest, CharactersNoFontHasAreListedOnceEachAndAtMostFive) {
        const TextCoverage coverage(ShippedSettings());

        EXPECT_EQ(Problem(coverage, "a\u4E2D\n\t\u4E2D\u6587"), "xx: the string 'key' holds U+4E2D, U+6587, which the fonts of the family 'PT Sans' lack");
        EXPECT_NE(Problem(coverage, "\u4E00\u4E01\u4E02\u4E03\u4E04\u4E05").find("U+4E04,"), String::npos);
        EXPECT_EQ(Problem(coverage, "\u4E00\u4E01\u4E02\u4E03\u4E04\u4E05").find("U+4E05"), String::npos);
    }

    TEST_F(UIStringGlyphsTest, TheShippedFontsDrawLatinCyrillicAndAnIconInOneString) {
        const TextCoverage coverage(ShippedSettings());

        EXPECT_EQ(Problem(coverage, String("Play ") + kIconText + " \u041F\u0443\u0441\u043A, {n}!\r\n"), "");
    }

    TEST_F(UIStringGlyphsTest, AFamilyWithNoFallbackForACharacterIsNamed) {
        TextSettings settings = TextSettings::Default();
        FontFamily display;
        display.name = "Display"_intern;
        display.faces.push_back({400, PoolString::Intern(kIconFontPath)});
        settings.families.push_back(eastl::move(display));
        const TextCoverage coverage(settings);

        // The default font has both, the family has no Cyrillic and only maps its letters to nothing
        EXPECT_EQ(Problem(coverage, "\u041F"), "xx: the string 'key' holds U+041F, which the fonts of the family 'Display' lack");
        EXPECT_EQ(Problem(coverage, "a"), "xx: the string 'key' holds U+0061, which the fonts of the family 'Display' lack");
        // The family has the icon and the default font, which no family gave, does not
        EXPECT_EQ(Problem(coverage, kIconText), "xx: the string 'key' holds U+E038, which the fonts of the default font lack");
    }

    /// `config:UIStrings` as a document over a file of its own, with the fonts of the shipped TextConfig.xml
    class UIStringGlyphsDocumentTest : public UIStringGlyphsTest {
    protected:
        void SetUp() override {
            _root = TestTempDirectory("BagiEngineUIStringGlyphsTest");
            MakeEmptyDirectory(_root);
            MakeDirectory(_root / "assets");
        }

        void TearDown() override {
            _source.reset();
            RemoveDirectory(_root);
        }

        [[nodiscard]] Path File() const {
            return _root / "config" / "UIStrings.xml";
        }

        ContentDocument& Open(StringView text) {
            _source.reset();
            WriteFile(File(), text);
            if (!_mounted) {
                _fileSystem.AddContentRoot(_root);
                _fileSystem.Initialize();
                _mounted = true;
            }
            _source = MakeUnique<XmlShapeDocumentSource>(_fileSystem, _registry);
            return *_source->Open("config/UIStrings.xml").value();
        }

        static Vector<String> Errors(ContentDocument& document) {
            ContentFindings findings;
            const ContentCheckSources sources;
            EXPECT_TRUE(document.Validate(sources, findings).has_value());
            Vector<String> errors;
            for (const ContentFinding& finding : findings.GetKept()) {
                if (finding.severity == ContentSeverity::Error) {
                    errors.push_back(finding.message);
                }
            }
            return errors;
        }

        const ScopedTextSettings _settings{ShippedSettings()};
        Path _root;
        bool _mounted = false;
        FileSystem _fileSystem;
        XmlShapeRegistry _registry;
        UniquePtr<XmlShapeDocumentSource> _source;
    };

    TEST_F(UIStringGlyphsDocumentTest, ASaveWithATextThatCannotBeDrawnIsRefusedAndValidateNamesTheString) {
        ContentDocument& document = Open(kTable);
        ContentAddress address;
        address.path = "languages[0].strings[1].other";
        ASSERT_TRUE(document.Set(address, PropertyValue(std::in_place_type<String>, "{n} \u4E2D")).has_value());

        const Vector<String> expected{"languages[0].strings[1]: en: the string 'points' [other] holds U+4E2D, which the fonts of the family 'PT Sans' lack"};
        EXPECT_EQ(Errors(document), expected);
        EXPECT_FALSE(document.Save().has_value());
        EXPECT_EQ(ReadFile(File()), kTable);
    }

    TEST_F(UIStringGlyphsDocumentTest, TheShippedTablesPass) {
        for (const StringView tool : {StringView("demo"), StringView("stress")}) {
            EXPECT_EQ(Errors(Open(ReadFile(ToolFile(tool)))), Vector<String>{}) << String(tool).c_str();
        }
    }

}  // namespace BECore::Tests
