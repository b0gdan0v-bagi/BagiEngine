#include <BECore/GameManager/CoreManager.h>
#include <BECore/UI/UIColor.h>
#include <BECore/UI/UIContrast.h>
#include <BECore/UI/UIThemes.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/UITableTestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr Color LightPrimary{51, 170, 102, 255};
        constexpr Color DarkPrimary{0, 90, 40, 255};
        constexpr Color LightText{20, 20, 20, 255};

        /// "light" with `primary` and `text`, "dark" with `primary` only
        UIThemes MakeTable() {
            UIThemes themes;
            themes.Set("light"_intern, "primary", LightPrimary);
            themes.Set("light"_intern, "text", LightText);
            themes.Set("dark"_intern, "primary", DarkPrimary);
            return themes;
        }

    }  // namespace

    TEST(UIThemesTest, ASetColorCanBeFound) {
        UIThemes themes;
        EXPECT_FALSE(themes.Find("primary").has_value());

        EXPECT_TRUE(themes.Set("light"_intern, "primary", LightPrimary));

        ASSERT_TRUE(themes.Find("primary").has_value());
        EXPECT_TRUE(ColorsEqual(Require(themes.Find("primary")), LightPrimary));
        EXPECT_FALSE(themes.Find("text").has_value());
    }

    TEST(UIThemesTest, TheFirstThemeSetIsTheDefaultAndTheCurrentOne) {
        UIThemes themes = MakeTable();

        EXPECT_EQ(themes.GetDefaultTheme(), "light"_intern);
        EXPECT_EQ(themes.GetTheme(), "light"_intern);
        ASSERT_EQ(themes.GetThemes().size(), 2u);
        EXPECT_EQ(themes.GetThemes()[0], "light"_intern);
        EXPECT_EQ(themes.GetThemes()[1], "dark"_intern);
    }

    TEST(UIThemesTest, TheCurrentThemeWinsOverTheDefaultOne) {
        UIThemes themes = MakeTable();

        EXPECT_TRUE(themes.SetTheme("dark"_intern));

        EXPECT_EQ(themes.GetTheme(), "dark"_intern);
        EXPECT_TRUE(ColorsEqual(Require(themes.Find("primary")), DarkPrimary));
    }

    TEST(UIThemesTest, ATokenMissingInTheCurrentThemeFallsBackToTheDefaultOne) {
        UIThemes themes = MakeTable();
        themes.SetTheme("dark"_intern);

        ASSERT_TRUE(themes.Find("text").has_value());
        EXPECT_TRUE(ColorsEqual(Require(themes.Find("text")), LightText));
        EXPECT_FALSE(themes.HasToken("dark"_intern, "text"));
    }

    TEST(UIThemesTest, FindingByAPooledNameAnswersLikeFindingByText) {
        UIThemes themes = MakeTable();
        themes.SetTheme("dark"_intern);

        EXPECT_TRUE(ColorsEqual(Require(themes.Find("primary"_intern)), DarkPrimary));
        EXPECT_TRUE(ColorsEqual(Require(themes.Find("text"_intern)), LightText)) << "the fallback to the default theme";
        EXPECT_FALSE(themes.Find("accent"_intern).has_value());
    }

    TEST(UIThemesTest, ATokenOfNoThemeIsNotFoundAndFindingNeverAddsToThePoolOfNames) {
        UIThemes themes = MakeTable();

        EXPECT_FALSE(themes.Find("never-interned-token-of-uithemestest").has_value());

        EXPECT_FALSE(PoolString::Find(StringView{"never-interned-token-of-uithemestest"}).has_value());
    }

    TEST(UIThemesTest, AThemeWithoutColorsIsRefusedAndTheOldOneKept) {
        UIThemes themes = MakeTable();
        themes.SetTheme("dark"_intern);
        const uint64_t version = themes.GetVersion();

        EXPECT_FALSE(themes.SetTheme("sepia"_intern));
        EXPECT_FALSE(themes.SetTheme(PoolString{}));

        EXPECT_EQ(themes.GetTheme(), "dark"_intern);
        EXPECT_EQ(themes.GetVersion(), version);
        EXPECT_FALSE(themes.HasTheme("sepia"_intern));
        EXPECT_TRUE(themes.HasTheme("dark"_intern));
    }

    TEST(UIThemesTest, ABadTokenNameOrAnEmptyThemeIsRefused) {
        UIThemes themes;

        EXPECT_FALSE(themes.Set("light"_intern, "", LightPrimary));
        EXPECT_FALSE(themes.Set("light"_intern, "1st", LightPrimary));
        EXPECT_FALSE(themes.Set("light"_intern, "-x", LightPrimary));
        EXPECT_FALSE(themes.Set("light"_intern, "_x", LightPrimary));
        EXPECT_FALSE(themes.Set("light"_intern, "a b", LightPrimary));
        EXPECT_FALSE(themes.Set("light"_intern, "a.b", LightPrimary));
        EXPECT_FALSE(themes.Set("light"_intern, "@a", LightPrimary));
        EXPECT_FALSE(themes.Set(PoolString{}, "primary", LightPrimary));

        EXPECT_TRUE(themes.GetThemes().empty());
        EXPECT_TRUE(themes.GetTokens().empty());
        EXPECT_EQ(themes.GetVersion(), 1u);
    }

    TEST(UIThemesTest, ATokenNameIsALetterThenLettersDigitsUnderscoresAndHyphens) {
        EXPECT_TRUE(UIThemes::IsValidToken("primary"));
        EXPECT_TRUE(UIThemes::IsValidToken("Panel2"));
        EXPECT_TRUE(UIThemes::IsValidToken("text-muted_2"));
        EXPECT_FALSE(UIThemes::IsValidToken(""));
        EXPECT_FALSE(UIThemes::IsValidToken("2panel"));
        EXPECT_FALSE(UIThemes::IsValidToken("panel color"));
        EXPECT_FALSE(UIThemes::IsValidToken("panel)"));
    }

    TEST(UIThemesTest, TheVersionStartsAtOneAndGrowsOnAChangeOnly) {
        UIThemes themes;
        EXPECT_EQ(themes.GetVersion(), 1u);

        themes.Set("light"_intern, "primary", LightPrimary);
        const uint64_t afterSet = themes.GetVersion();
        EXPECT_GT(afterSet, 1u);

        themes.Set("light"_intern, "primary", LightPrimary);
        EXPECT_EQ(themes.GetVersion(), afterSet);

        themes.Set("light"_intern, "primary", DarkPrimary);
        const uint64_t afterChange = themes.GetVersion();
        EXPECT_GT(afterChange, afterSet);

        themes.Set("dark"_intern, "primary", DarkPrimary);
        const uint64_t afterSecond = themes.GetVersion();

        EXPECT_TRUE(themes.SetTheme("dark"_intern));
        const uint64_t afterSwitch = themes.GetVersion();
        EXPECT_GT(afterSwitch, afterSecond);

        EXPECT_TRUE(themes.SetTheme("dark"_intern));
        EXPECT_EQ(themes.GetVersion(), afterSwitch);

        themes.SetDefaultTheme("dark"_intern);
        const uint64_t afterDefault = themes.GetVersion();
        EXPECT_GT(afterDefault, afterSwitch);
        themes.SetDefaultTheme("dark"_intern);
        EXPECT_EQ(themes.GetVersion(), afterDefault);

        themes.Clear();
        EXPECT_GT(themes.GetVersion(), afterDefault);
    }

    TEST(UIThemesTest, ChoosingTheCurrentThemeAsTheEffectiveOneKeepsTheVersion) {
        UIThemes themes = MakeTable();
        const uint64_t version = themes.GetVersion();

        EXPECT_TRUE(themes.SetTheme("light"_intern));  // the default is the effective theme already

        EXPECT_EQ(themes.GetVersion(), version);
    }

    TEST(UIThemesTest, ClearDropsEverythingAndTheVersionNeverGoesBack) {
        UIThemes themes = MakeTable();
        themes.SetTheme("dark"_intern);
        const uint64_t before = themes.GetVersion();

        themes.Clear();

        EXPECT_TRUE(themes.GetThemes().empty());
        EXPECT_TRUE(themes.GetTokens().empty());
        EXPECT_TRUE(themes.GetDefaultTheme().Empty());
        EXPECT_TRUE(themes.GetTheme().Empty());
        EXPECT_FALSE(themes.Find("primary").has_value());
        EXPECT_GT(themes.GetVersion(), before);

        themes.Clear();
        EXPECT_GT(themes.GetVersion(), before + 1);
    }

    TEST(UIThemesTest, TheTokensAreTheUnionOfTheThemesAndHasTokenLooksAtOneTheme) {
        UIThemes themes = MakeTable();
        themes.Set("dark"_intern, "accent", DarkPrimary);

        ASSERT_EQ(themes.GetTokens().size(), 3u);
        EXPECT_EQ(themes.GetTokens()[0], "primary"_intern);
        EXPECT_EQ(themes.GetTokens()[1], "text"_intern);
        EXPECT_EQ(themes.GetTokens()[2], "accent"_intern);
        EXPECT_TRUE(themes.HasToken("light"_intern, "primary"));
        EXPECT_TRUE(themes.HasToken("light"_intern, "text"));
        EXPECT_FALSE(themes.HasToken("light"_intern, "accent"));
        EXPECT_FALSE(themes.HasToken("dark"_intern, "text"));
        EXPECT_FALSE(themes.HasToken("sepia"_intern, "primary"));
    }

    TEST(UIThemesTest, ADefaultThemeWithNoColorsIsATableWithNoFallback) {
        UIThemes themes = MakeTable();
        themes.SetDefaultTheme("sepia"_intern);
        themes.SetTheme("dark"_intern);

        EXPECT_TRUE(themes.Find("primary").has_value());
        EXPECT_FALSE(themes.Find("text").has_value());
    }

    TEST(UIThemesTest, LoadFromXmlReadsThemesColorsAndTheDefault) {
        UIThemes themes;

        const auto problems = LoadTableXml(themes, R"(<UIThemes default="dark">
            <theme id="light"><color name="primary" value="#33aa66"/><color name="text" value="20,20,20,255"/></theme>
            <theme id="dark"><color name="primary" value="#005A28FF"/></theme>
        </UIThemes>)");

        EXPECT_TRUE(problems.empty());
        EXPECT_EQ(themes.GetDefaultTheme(), "dark"_intern);
        EXPECT_TRUE(ColorsEqual(Require(themes.Find("primary")), DarkPrimary));
        EXPECT_FALSE(themes.Find("text").has_value());
        themes.SetTheme("light"_intern);
        EXPECT_TRUE(ColorsEqual(Require(themes.Find("primary")), LightPrimary));
        EXPECT_TRUE(ColorsEqual(Require(themes.Find("text")), LightText));
    }

    TEST(UIThemesTest, LoadFromXmlReportsWhatItSkipsAndLoadsTheRest) {
        UIThemes themes;

        const auto problems = LoadTableXml(themes, R"(<UIThemes default="sepia">
            <theme><color name="a" value="#000000"/></theme>
            <theme id="light">
                <color value="#000000"/>
                <color name="1bad" value="#000000"/>
                <color name="nov"/>
                <color name="notcolor" value="purple-ish"/>
                <color name="dup" value="#111111"/>
                <color name="dup" value="#222222"/>
                <color name="good" value="#333333"/>
                <stray/>
            </theme>
            <theme id="empty"/>
            <thing/>
        </UIThemes>)");

        EXPECT_TRUE(Mentions(problems, "has no id"));
        EXPECT_TRUE(Mentions(problems, "has no name"));
        EXPECT_TRUE(Mentions(problems, "1bad"));
        EXPECT_TRUE(Mentions(problems, "'nov' has no value"));
        EXPECT_TRUE(Mentions(problems, "purple-ish"));
        EXPECT_TRUE(Mentions(problems, "'dup' is set twice"));
        EXPECT_TRUE(Mentions(problems, "stray"));
        EXPECT_TRUE(Mentions(problems, "'empty' has no colours"));
        EXPECT_TRUE(Mentions(problems, "thing"));
        EXPECT_TRUE(Mentions(problems, "default theme 'sepia'"));
        EXPECT_EQ(problems.size(), 10u);

        EXPECT_EQ(themes.GetDefaultTheme(), "light"_intern);
        ASSERT_EQ(themes.GetThemes().size(), 1u);
        EXPECT_TRUE(ColorsEqual(Require(themes.Find("dup")), Color{17, 17, 17, 255}));
        EXPECT_TRUE(ColorsEqual(Require(themes.Find("good")), Color{51, 51, 51, 255}));
        EXPECT_EQ(themes.GetTokens().size(), 2u);
    }

    TEST(UIThemesTest, LoadFromXmlOfAnEmptyNodeAddsNothing) {
        UIThemes themes;

        EXPECT_TRUE(themes.LoadFromXml(XmlNode{}).empty());
        EXPECT_TRUE(LoadTableXml(themes, "<UIThemes/>").empty());

        EXPECT_TRUE(themes.GetThemes().empty());
        EXPECT_EQ(themes.GetVersion(), 1u);
    }

    TEST(UIThemesTest, LoadFromXmlReadsTheContrastPairsInFileOrder) {
        UIThemes themes;

        const auto problems = LoadTableXml(themes, R"(<UIThemes>
            <contrast text="text" on="panel"/>
            <theme id="light"><color name="text" value="#000000"/></theme>
            <contrast text="muted" on="panel" min="3"/>
            <contrast text="text" on="accent" min=" 7.5 "/>
        </UIThemes>)");

        EXPECT_TRUE(problems.empty());
        const auto& pairs = themes.GetContrastPairs();
        ASSERT_EQ(pairs.size(), 3u);
        EXPECT_EQ(pairs[0].text, "text"_intern);
        EXPECT_EQ(pairs[0].on, "panel"_intern);
        EXPECT_FLOAT_EQ(pairs[0].minRatio, kWcagAa);
        EXPECT_EQ(pairs[1].text, "muted"_intern);
        EXPECT_FLOAT_EQ(pairs[1].minRatio, 3.0f);
        EXPECT_FLOAT_EQ(pairs[2].minRatio, 7.5f);
    }

    TEST(UIThemesTest, ABadContrastPairIsReportedAndSkippedAndTheRestLoads) {
        UIThemes themes;

        const auto problems = LoadTableXml(themes, R"(<UIThemes>
            <theme id="light"><color name="text" value="#000000"/></theme>
            <contrast on="panel"/>
            <contrast text="text"/>
            <contrast text="1bad" on="panel"/>
            <contrast text="text" on="a b"/>
            <contrast text="text" on="low" min="0.5"/>
            <contrast text="text" on="high" min="22"/>
            <contrast text="text" on="word" min="strong"/>
            <contrast text="text" on="nan" min="nan"/>
            <contrast text="text" on="panel" min="3"/>
            <contrast text="text" on="panel" min="7"/>
            <contrast text="text" on="surface"/>
        </UIThemes>)");

        EXPECT_TRUE(Mentions(problems, "no text or no on"));
        EXPECT_TRUE(Mentions(problems, "'1bad'"));
        EXPECT_TRUE(Mentions(problems, "'a b'"));
        EXPECT_TRUE(Mentions(problems, "'0.5'"));
        EXPECT_TRUE(Mentions(problems, "'22'"));
        EXPECT_TRUE(Mentions(problems, "'strong'"));
        EXPECT_TRUE(Mentions(problems, "'nan'"));
        EXPECT_TRUE(Mentions(problems, "declared twice"));
        EXPECT_EQ(problems.size(), 9u);
        const auto& pairs = themes.GetContrastPairs();
        ASSERT_EQ(pairs.size(), 2u);
        EXPECT_FLOAT_EQ(pairs[0].minRatio, 3.0f);  // the first of a repeated pair stays
        EXPECT_EQ(pairs[1].on, "surface"_intern);
        EXPECT_EQ(themes.GetThemes().size(), 1u);
    }

    TEST(UIThemesTest, ContrastPairsDoNotMoveTheVersionAndClearDropsThem) {
        UIThemes themes = MakeTable();
        const uint64_t version = themes.GetVersion();

        LoadTableXml(themes, R"(<UIThemes><contrast text="text" on="primary"/></UIThemes>)");

        EXPECT_EQ(themes.GetVersion(), version);
        ASSERT_EQ(themes.GetContrastPairs().size(), 1u);
        themes.Clear();
        EXPECT_TRUE(themes.GetContrastPairs().empty());
    }

    TEST(UIThemesTest, GetContrastUsesTheColoursOfThatThemeWithTheFallbackToTheDefault) {
        UIThemes themes;
        themes.Set("light"_intern, "text", Color{255, 255, 255, 255});
        themes.Set("light"_intern, "plate", Color{0x76, 0x76, 0x76, 255});
        themes.Set("dark"_intern, "plate", Color{0, 0, 0, 255});
        const UIContrastPair pair{"text"_intern, "plate"_intern, kWcagAa};

        EXPECT_NEAR(Require(themes.GetContrast("light"_intern, pair)), 4.54f, 0.01f);
        // "dark" has no `text`: the default theme's white is used against its own plate
        EXPECT_NEAR(Require(themes.GetContrast("dark"_intern, pair)), 21.0f, 0.01f);
        EXPECT_NEAR(Require(themes.GetContrast("sepia"_intern, pair)), 4.54f, 0.01f);
    }

    TEST(UIThemesTest, GetContrastIsNothingWhenATokenHasNoColour) {
        UIThemes themes = MakeTable();

        EXPECT_FALSE(themes.GetContrast("light"_intern, UIContrastPair{"text"_intern, "never-set"_intern, kWcagAa}).has_value());
        EXPECT_FALSE(themes.GetContrast("light"_intern, UIContrastPair{"never-set"_intern, "text"_intern, kWcagAa}).has_value());
    }

    TEST(UIThemesTest, RemoveTakesAColourOutAndATokenOnlyThatThemeHadLeavesTheTokens) {
        UIThemes themes = MakeTable();
        themes.Set("dark"_intern, "accent", DarkPrimary);

        EXPECT_TRUE(themes.Remove("dark"_intern, "accent"));

        EXPECT_FALSE(themes.HasToken("dark"_intern, "accent"));
        ASSERT_EQ(themes.GetTokens().size(), 2u);
        EXPECT_EQ(themes.GetTokens()[0], "primary"_intern);
        EXPECT_EQ(themes.GetTokens()[1], "text"_intern);
        EXPECT_TRUE(themes.HasTheme("dark"_intern));
    }

    TEST(UIThemesTest, RemoveOfATokenAnotherThemeHasKeepsItAndTheFallbackShowsAgain) {
        UIThemes themes = MakeTable();
        themes.SetTheme("dark"_intern);
        ASSERT_TRUE(ColorsEqual(Require(themes.Find("primary")), DarkPrimary));

        EXPECT_TRUE(themes.Remove("dark"_intern, "primary"));

        EXPECT_TRUE(ColorsEqual(Require(themes.Find("primary")), LightPrimary));
        EXPECT_EQ(themes.GetTokens().size(), 2u);
    }

    TEST(UIThemesTest, RemoveRefusesWhatIsNotThere) {
        UIThemes themes = MakeTable();
        const uint64_t version = themes.GetVersion();

        EXPECT_FALSE(themes.Remove("dark"_intern, "text"));
        EXPECT_FALSE(themes.Remove("sepia"_intern, "primary"));
        EXPECT_FALSE(themes.Remove("light"_intern, "never-interned-token-of-uithemestest-remove"));

        EXPECT_EQ(themes.GetVersion(), version);
        EXPECT_EQ(themes.GetTokens().size(), 2u);
    }

    TEST(UIThemesTest, RemoveMovesTheVersionOnlyWhenTheEffectiveColourChanged) {
        UIThemes themes = MakeTable();  // "light" is current: "dark"'s colour is not drawn
        const uint64_t version = themes.GetVersion();

        EXPECT_TRUE(themes.Remove("dark"_intern, "primary"));
        EXPECT_EQ(themes.GetVersion(), version);

        EXPECT_TRUE(themes.Remove("light"_intern, "text"));
        EXPECT_GT(themes.GetVersion(), version);
    }

    TEST(UIThemesTest, RemoveThemeTakesTheThemeAndTheTokensOnlyItHadOut) {
        UIThemes themes = MakeTable();
        themes.Set("sepia"_intern, "accent", DarkPrimary);
        themes.Set("sepia"_intern, "primary", DarkPrimary);

        EXPECT_TRUE(themes.RemoveTheme("sepia"_intern));

        EXPECT_FALSE(themes.HasTheme("sepia"_intern));
        ASSERT_EQ(themes.GetThemes().size(), 2u);
        EXPECT_EQ(themes.GetThemes()[1], "dark"_intern);
        ASSERT_EQ(themes.GetTokens().size(), 2u);
        EXPECT_EQ(themes.GetTokens()[0], "primary"_intern);
        EXPECT_FALSE(themes.SetTheme("sepia"_intern));
    }

    TEST(UIThemesTest, RemoveThemeOfTheCurrentThemeGivesTheDefaultBackAndMovesTheVersion) {
        UIThemes themes = MakeTable();
        themes.SetTheme("dark"_intern);
        const uint64_t version = themes.GetVersion();

        EXPECT_TRUE(themes.RemoveTheme("dark"_intern));

        EXPECT_EQ(themes.GetTheme(), "light"_intern);
        EXPECT_GT(themes.GetVersion(), version);
    }

    TEST(UIThemesTest, RemoveThemeRefusesTheDefaultAndAThemeItDoesNotHave) {
        UIThemes themes = MakeTable();
        const uint64_t version = themes.GetVersion();

        EXPECT_FALSE(themes.RemoveTheme("light"_intern));
        EXPECT_FALSE(themes.RemoveTheme("sepia"_intern));

        EXPECT_EQ(themes.GetVersion(), version);
        EXPECT_EQ(themes.GetThemes().size(), 2u);
    }

    TEST(UIThemesTest, RemoveThemeOfAThemeThatIsNotDrawnKeepsTheVersion) {
        UIThemes themes = MakeTable();
        const uint64_t version = themes.GetVersion();

        EXPECT_TRUE(themes.RemoveTheme("dark"_intern));

        EXPECT_EQ(themes.GetVersion(), version);
    }

    class UIThemesServiceTest : public ::testing::Test {
    protected:
        void TearDown() override {
            CoreManager::GetUIThemes().Clear();  // the table is global: the next test starts with none, and with no current theme
        }
    };

    TEST_F(UIThemesServiceTest, TheEngineHoldsATableAndShipsNoThemes) {
        UIThemes& themes = CoreManager::GetUIThemes();

        EXPECT_TRUE(themes.GetThemes().empty());
        EXPECT_TRUE(themes.Set("light"_intern, "primary", LightPrimary));
        EXPECT_TRUE(ColorsEqual(Require(CoreManager::GetUIThemes().Find("primary")), LightPrimary));
    }

}  // namespace BECore::Tests
