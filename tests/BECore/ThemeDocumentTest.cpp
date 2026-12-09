#include <BECore/UI/UIThemes.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/UITableTestSupport.h>
#include <Widgets/ThemeEditor/ThemeDocument.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kShape = "\xEF\xBB\xBF<?xml version=\"1.0\" encoding=\"UTF-8\"?>\r\n"
                                      "<!-- The themes of the demo. -->\r\n"
                                      "<UIThemes default='night'>\r\n"
                                      "    <theme id=\"night\">\r\n"
                                      "        <color name=\"plate\" value=\"#242834\"/>\r\n"
                                      "        <!-- the accent -->\r\n"
                                      "        <color name=\"ok\" value=\"40,90,60,255\"/>\r\n"
                                      "        <color name=\"text\" value=\"#F0F0F0\" />\r\n"
                                      "    </theme>\r\n"
                                      "    <theme id=\"day\">\r\n"
                                      "        <color name=\"plate\" value=\"62,92,140,255\"/>\r\n"
                                      "    </theme>\r\n"
                                      "    <contrast text=\"text\" on=\"plate\" min=\"4.5\"/>\r\n"
                                      "</UIThemes>\r\n";

        constexpr Color kNight{36, 40, 52, 255};

        void Load(ThemeDocument& document, StringView text) {
            String error;
            ASSERT_TRUE(document.Load(text, error)) << error.c_str();
        }

        String Build(const ThemeDocument& document) {
            String out;
            String error;
            EXPECT_TRUE(document.BuildText(out, error)) << error.c_str();
            return out;
        }

        /// What the game would read from @p text
        void LoadThemes(UIThemes& themes, StringView text) {
            const String copy{text};
            EXPECT_TRUE(LoadTableXml(themes, copy.c_str()).empty());
        }

        bool Equal(Optional<Color> a, const Color& b) {
            return a && ColorsEqual(*a, b);
        }

        size_t Count(StringView text, StringView part) {
            size_t count = 0;
            for (size_t at = text.find(part); at != StringView::npos; at = text.find(part, at + part.size())) {
                ++count;
            }
            return count;
        }

    }  // namespace

    TEST(ThemeDocumentTest, NoEditGivesTheBytesOfTheFile) {
        ThemeDocument document;
        Load(document, kShape);

        EXPECT_FALSE(document.IsDirty());
        EXPECT_EQ(Build(document), String{kShape});
    }

    TEST(ThemeDocumentTest, ItReadsThemesTokensAndPairsInFileOrder) {
        ThemeDocument document;
        Load(document, kShape);

        ASSERT_EQ(document.GetThemes().size(), 2u);
        EXPECT_EQ(document.GetThemes()[0], "night"_intern);
        EXPECT_EQ(document.GetThemes()[1], "day"_intern);
        EXPECT_EQ(document.GetDefaultTheme(), "night"_intern);
        ASSERT_EQ(document.GetAllTokens().size(), 3u);
        EXPECT_EQ(document.GetAllTokens()[2], "text"_intern);
        EXPECT_EQ(document.GetTokens("day"_intern).size(), 1u);
        EXPECT_TRUE(Equal(document.GetOwnColor("night"_intern, "plate"), kNight));
        EXPECT_FALSE(document.GetOwnColor("day"_intern, "ok").has_value());
        EXPECT_TRUE(Equal(document.GetColor("day"_intern, "ok"), Color{40, 90, 60, 255}));
        ASSERT_EQ(document.GetPairs().size(), 1u);
        EXPECT_EQ(document.GetPairs()[0].on, "plate"_intern);
    }

    TEST(ThemeDocumentTest, AnEditChangesOnlyItsValueAndKeepsTheTextForm) {
        ThemeDocument document;
        Load(document, kShape);

        EXPECT_TRUE(document.SetColor("night"_intern, "plate", Color{1, 2, 3, 255}));
        EXPECT_TRUE(document.SetColor("night"_intern, "ok", Color{10, 20, 30, 128}));
        EXPECT_TRUE(document.SetColor("night"_intern, "text", Color{255, 170, 0, 255}));
        EXPECT_TRUE(document.IsDirty());

        String expected{kShape};
        const auto replace = [&expected](StringView from, StringView to) {
            const size_t at = expected.find(from.data(), 0, from.size());
            ASSERT_NE(at, String::npos);
            expected.replace(at, from.size(), to.data(), to.size());
        };
        replace("#242834", "#010203");
        replace("40,90,60,255", "10,20,30,128");
        replace("#F0F0F0", "#FFAA00");
        EXPECT_EQ(Build(document), expected);
    }

    TEST(ThemeDocumentTest, AHexValueGrowsAnAlphaAndKeepsTheCaseOfItsDigits) {
        ThemeDocument document;
        Load(document, "<UIThemes><theme id=\"a\"><color name=\"x\" value=\"#aabbcc\"/><color name=\"y\" value=\"#AABBCCDD\"/></theme></UIThemes>");

        document.SetColor("a"_intern, "x", Color{0xde, 0xad, 0xbe, 0x80});
        document.SetColor("a"_intern, "y", Color{0xde, 0xad, 0xbe, 255});

        const String text = Build(document);
        EXPECT_NE(text.find("value=\"#deadbe80\""), String::npos);
        EXPECT_NE(text.find("value=\"#DEADBEFF\""), String::npos);
    }

    TEST(ThemeDocumentTest, AnEditBackToTheFileValueIsNoEdit) {
        ThemeDocument document;
        Load(document, kShape);

        document.SetColor("night"_intern, "plate", Color{1, 2, 3, 255});
        document.SetColor("night"_intern, "plate", kNight);

        EXPECT_FALSE(document.IsDirty());
        EXPECT_EQ(Build(document), String{kShape});
    }

    TEST(ThemeDocumentTest, TwoEditsOfOneTokenKeepTheLast) {
        ThemeDocument document;
        Load(document, kShape);

        document.SetColor("day"_intern, "plate", Color{1, 1, 1, 255});
        document.SetColor("day"_intern, "plate", Color{9, 9, 9, 255});

        UIThemes themes;
        LoadThemes(themes, Build(document));
        themes.SetTheme("day"_intern);
        EXPECT_TRUE(Equal(themes.Find("plate"), Color{9, 9, 9, 255}));
    }

    TEST(ThemeDocumentTest, ATokenAddedToATheme) {
        ThemeDocument document;
        Load(document, kShape);

        EXPECT_TRUE(document.SetColor("day"_intern, "text", Color{5, 6, 7, 255}));
        EXPECT_TRUE(document.SetColor("day"_intern, "ok", Color{8, 9, 10, 255}));

        ASSERT_EQ(document.GetTokens("day"_intern).size(), 3u);
        // In the order of the file: plate, ok, text
        EXPECT_EQ(document.GetTokens("day"_intern)[1], "ok"_intern);
        const String text = Build(document);
        const size_t plate = text.find("62,92,140,255");
        const size_t ok = text.find("name=\"ok\" value=\"8,9,10,255\"");
        const size_t added = text.find("name=\"text\" value=\"5,6,7,255\"");
        EXPECT_LT(plate, ok);
        EXPECT_LT(ok, added);
        EXPECT_LT(added, text.find("</theme>", added));

        UIThemes themes;
        LoadThemes(themes, text);
        themes.SetTheme("day"_intern);
        EXPECT_TRUE(themes.HasToken("day"_intern, "text"));
        EXPECT_TRUE(Equal(themes.Find("ok"), Color{8, 9, 10, 255}));
    }

    TEST(ThemeDocumentTest, ATokenBeforeEveryOtherOneOfTheThemeGoesFirst) {
        ThemeDocument document;
        Load(document, "<UIThemes><theme id=\"a\"><color name=\"x\" value=\"1,1,1,255\"/><color name=\"y\" value=\"2,2,2,255\"/></theme>"
                       "<theme id=\"b\"><color name=\"y\" value=\"3,3,3,255\"/></theme></UIThemes>");

        document.SetColor("b"_intern, "x", Color{4, 4, 4, 255});

        EXPECT_EQ(document.GetTokens("b"_intern)[0], "x"_intern);
        const String text = Build(document);
        EXPECT_LT(text.find("value=\"4,4,4,255\""), text.find("value=\"3,3,3,255\""));
    }

    TEST(ThemeDocumentTest, ARefusedEditChangesNothing) {
        ThemeDocument document;
        Load(document, kShape);

        EXPECT_FALSE(document.SetColor("missing"_intern, "plate", kNight));
        EXPECT_FALSE(document.SetColor("night"_intern, "nobody-has-it", kNight));
        EXPECT_FALSE(document.IsDirty());
    }

    TEST(ThemeDocumentTest, ADuplicateIsAThemeTheGameReadsWithTheSameColours) {
        ThemeDocument document;
        Load(document, kShape);
        document.SetColor("night"_intern, "ok", Color{1, 2, 3, 255});
        String error;

        ASSERT_TRUE(document.DuplicateTheme("night"_intern, "night-2", error)) << error.c_str();
        EXPECT_TRUE(document.SetColor("night-2"_intern, "plate", Color{7, 7, 7, 255}));

        ASSERT_EQ(document.GetThemes().size(), 3u);
        EXPECT_EQ(document.GetThemes()[2], "night-2"_intern);
        EXPECT_TRUE(document.IsDirty());
        const String text = Build(document);
        UIThemes themes;
        LoadThemes(themes, text);
        ASSERT_EQ(themes.GetThemes().size(), 3u);
        themes.SetTheme("night-2"_intern);
        EXPECT_TRUE(Equal(themes.Find("plate"), Color{7, 7, 7, 255}));
        EXPECT_TRUE(Equal(themes.Find("ok"), Color{1, 2, 3, 255}));
        EXPECT_TRUE(Equal(themes.Find("text"), Color{240, 240, 240, 255}));
        // The text forms of the source stay, and the new theme stands before the pairs
        EXPECT_NE(text.find("name=\"text\" value=\"#F0F0F0\""), String::npos);
        EXPECT_LT(text.find("id=\"night-2\""), text.find("<contrast"));
        EXPECT_EQ(Count(text, "<theme "), 3u);
    }

    TEST(ThemeDocumentTest, ADuplicateOfADuplicateAndTwoDuplicatesInOrder) {
        ThemeDocument document;
        Load(document, kShape);
        String error;

        ASSERT_TRUE(document.DuplicateTheme("day"_intern, "copy", error)) << error.c_str();
        ASSERT_TRUE(document.DuplicateTheme("copy"_intern, "copy-2", error)) << error.c_str();

        UIThemes themes;
        LoadThemes(themes, Build(document));
        ASSERT_EQ(themes.GetThemes().size(), 4u);
        EXPECT_EQ(themes.GetThemes()[2], "copy"_intern);
        EXPECT_EQ(themes.GetThemes()[3], "copy-2"_intern);
    }

    TEST(ThemeDocumentTest, ADuplicateIsRefusedForABadOrUsedIdOrAMissingSource) {
        ThemeDocument document;
        Load(document, kShape);
        String error;

        EXPECT_FALSE(document.DuplicateTheme("night"_intern, "day", error));
        EXPECT_NE(error.find("day"), String::npos);
        EXPECT_FALSE(document.DuplicateTheme("night"_intern, "has space", error));
        EXPECT_FALSE(document.DuplicateTheme("night"_intern, "a\"b", error));
        EXPECT_FALSE(document.DuplicateTheme("night"_intern, "", error));
        EXPECT_FALSE(document.DuplicateTheme("missing"_intern, "x", error));
        EXPECT_FALSE(document.IsDirty());
    }

    TEST(ThemeDocumentTest, TheContrastRowsAndWhatTheGameRefusesAreLeftAlone) {
        constexpr StringView kText = "<UIThemes default=\"a\">\n"
                                     "  <theme id=\"a\">\n"
                                     "    <color name=\"x\" value=\"1,1,1,255\"/>\n"
                                     "    <color name=\"x\" value=\"9,9,9,255\"/>\n"
                                     "    <color name=\"bad name\" value=\"1,1,1,255\"/>\n"
                                     "    <color name=\"y\" value=\"nonsense\"/>\n"
                                     "  </theme>\n"
                                     "  <theme/>\n"
                                     "  <contrast text=\"x\" on=\"x\" min=\"3\"/>\n"
                                     "</UIThemes>\n";
        ThemeDocument document;
        Load(document, kText);

        ASSERT_EQ(document.GetTokens("a"_intern).size(), 1u);
        EXPECT_TRUE(Equal(document.GetOwnColor("a"_intern, "x"), Color{1, 1, 1, 255}));
        document.SetColor("a"_intern, "x", Color{2, 2, 2, 255});
        String error;
        ASSERT_TRUE(document.DuplicateTheme("a"_intern, "b", error));

        const String text = Build(document);
        EXPECT_NE(text.find("<color name=\"x\" value=\"9,9,9,255\"/>"), String::npos);
        EXPECT_NE(text.find("name=\"y\" value=\"nonsense\""), String::npos);
        EXPECT_NE(text.find("<theme/>"), String::npos);
        EXPECT_NE(text.find("<contrast text=\"x\" on=\"x\" min=\"3\"/>"), String::npos);
        EXPECT_EQ(document.GetPairs().size(), 1u);
    }

    TEST(ThemeDocumentTest, ADefaultThatNamesNoThemeIsTheFirstTheme) {
        ThemeDocument document;
        Load(document, "<UIThemes default=\"nowhere\"><theme id=\"a\"><color name=\"x\" value=\"1,1,1,255\"/></theme></UIThemes>");

        EXPECT_EQ(document.GetDefaultTheme(), "a"_intern);
    }

    TEST(ThemeDocumentTest, ATextThatDoesNotParseOrHasAnotherRootEmptiesTheDocument) {
        ThemeDocument document;
        Load(document, kShape);
        String error;

        EXPECT_FALSE(document.Load("<UIThemes><theme", error));
        EXPECT_FALSE(error.empty());
        EXPECT_TRUE(document.GetThemes().empty());
        EXPECT_FALSE(document.IsDirty());

        Load(document, kShape);
        error.clear();
        EXPECT_FALSE(document.Load("<UIStrings/>", error));
        EXPECT_NE(error.find("UIThemes"), String::npos);
        EXPECT_TRUE(document.GetThemes().empty());
        EXPECT_TRUE(document.GetPairs().empty());
    }

    TEST(ThemeDocumentTest, ADuplicateAndAnAddedColourTakeTheLayoutOfTheirNeighbours) {
        ThemeDocument document;
        Load(document, kShape);
        String error;

        ASSERT_TRUE(document.DuplicateTheme("night"_intern, "night-2", error)) << error.c_str();
        document.SetColor("day"_intern, "ok", Color{8, 9, 10, 255});

        String expected{kShape};
        const StringView added = "        <color name=\"ok\" value=\"8,9,10,255\"/>\r\n";
        const StringView copy = "    <theme id=\"night-2\">\r\n"
                                "        <color name=\"plate\" value=\"#242834\"/>\r\n"
                                "        <color name=\"ok\" value=\"40,90,60,255\"/>\r\n"
                                "        <color name=\"text\" value=\"#F0F0F0\"/>\r\n"
                                "    </theme>\r\n";
        const size_t dayEnd = expected.find("    </theme>\r\n    <contrast");
        expected.insert(dayEnd, added.data(), added.size());
        expected.insert(expected.find("    <contrast"), copy.data(), copy.size());
        EXPECT_EQ(Build(document), expected);
    }

}  // namespace BECore::Tests
