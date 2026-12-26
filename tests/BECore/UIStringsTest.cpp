#include <BECore/GameManager/CoreManager.h>
#include <BECore/Memory/ArenaAllocator.h>
#include <BECore/Memory/ScratchArena.h>
#include <BECore/UI/UIStrings.h>
#include <BECore/UI/UITextPainter.h>
#include <BECore/UI/UIVars.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/FreshText.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/UITableTestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        String Resolve(UIStrings& strings, const char* text) {
            return strings.Resolve(text);
        }

        /// English and Russian, "menu.start" in both and "menu.quit" in English only
        UIStrings MakeTable() {
            UIStrings strings;
            strings.Set("en"_intern, "menu.start", "Start");
            strings.Set("en"_intern, "menu.quit", "Quit");
            strings.Set("ru"_intern, "menu.start", "Начать");
            return strings;
        }

        /// "points" in English and in Russian, each with the forms its language has for whole numbers
        void AddPoints(UIStrings& strings) {
            strings.SetPlural("en"_intern, "points", UIPluralCategory::One, "{n} point");
            strings.SetPlural("en"_intern, "points", UIPluralCategory::Other, "{n} points");
            strings.SetPlural("ru"_intern, "points", UIPluralCategory::One, "{n} очко");
            strings.SetPlural("ru"_intern, "points", UIPluralCategory::Few, "{n} очка");
            strings.SetPlural("ru"_intern, "points", UIPluralCategory::Many, "{n} очков");
            strings.SetPlural("ru"_intern, "points", UIPluralCategory::Other, "{n} очка");
        }

        /// What a label shows of `{#points|n}` when the variable holds @p number
        String Points(UIStrings& strings, const char* number) {
            UIVars vars;
            vars.Set("n"_intern, StringView(number));
            return vars.Expand(strings.Resolve("{#points|n}", vars));
        }

    }  // namespace

    TEST(UIStringsTest, ASetStringCanBeFound) {
        UIStrings strings;
        EXPECT_FALSE(strings.Find("menu.start").has_value());

        EXPECT_TRUE(strings.Set("en"_intern, "menu.start", "Start"));

        ASSERT_TRUE(strings.Find("menu.start").has_value());
        EXPECT_EQ(Require(strings.Find("menu.start")), "Start");
        EXPECT_FALSE(strings.Find("menu.quit").has_value());
    }

    TEST(UIStringsTest, TheFirstLanguageSetIsTheDefaultAndTheCurrentOne) {
        UIStrings strings = MakeTable();

        EXPECT_EQ(strings.GetDefaultLanguage(), "en"_intern);
        EXPECT_EQ(strings.GetLanguage(), "en"_intern);
        ASSERT_EQ(strings.GetLanguages().size(), 2u);
        EXPECT_EQ(strings.GetLanguages()[0], "en"_intern);
        EXPECT_EQ(strings.GetLanguages()[1], "ru"_intern);
    }

    TEST(UIStringsTest, TheCurrentLanguageWinsOverTheDefaultOne) {
        UIStrings strings = MakeTable();

        EXPECT_TRUE(strings.SetLanguage("ru"_intern));

        EXPECT_EQ(strings.GetLanguage(), "ru"_intern);
        EXPECT_EQ(Require(strings.Find("menu.start")), "Начать");
    }

    TEST(UIStringsTest, AKeyMissingInTheCurrentLanguageFallsBackToTheDefaultOne) {
        UIStrings strings = MakeTable();
        strings.SetLanguage("ru"_intern);

        ASSERT_TRUE(strings.Find("menu.quit").has_value());
        EXPECT_EQ(Require(strings.Find("menu.quit")), "Quit");
    }

    TEST(UIStringsTest, AKeyMissingEverywhereShowsTheKeyAndIsRecordedOnce) {
        UIStrings strings = MakeTable();

        EXPECT_EQ(Resolve(strings, "{#menu.options}"), "menu.options");
        EXPECT_EQ(Resolve(strings, "{#menu.options}"), "menu.options");
        EXPECT_EQ(Resolve(strings, "a {#menu.options} b"), "a menu.options b");

        ASSERT_EQ(strings.GetMissing().size(), 1u);
        EXPECT_EQ(strings.GetMissing()[0].language, "en"_intern);
        EXPECT_EQ(strings.GetMissing()[0].key, "menu.options");
    }

    TEST(UIStringsTest, AnotherLanguageRecordsTheSameKeyAgain) {
        UIStrings strings = MakeTable();
        Resolve(strings, "{#menu.options}");
        strings.SetLanguage("ru"_intern);

        Resolve(strings, "{#menu.options}");
        Resolve(strings, "{#menu.other}");

        ASSERT_EQ(strings.GetMissing().size(), 3u);
        EXPECT_EQ(strings.GetMissing()[1].language, "ru"_intern);
        EXPECT_EQ(strings.GetMissing()[1].key, "menu.options");
        EXPECT_EQ(strings.GetMissing()[2].key, "menu.other");
    }

    TEST(UIStringsTest, AFoundKeyIsNotRecordedAndFindNeverRecords) {
        UIStrings strings = MakeTable();
        strings.SetLanguage("ru"_intern);

        Resolve(strings, "{#menu.start} {#menu.quit}");
        strings.Find("nothing");

        EXPECT_TRUE(strings.GetMissing().empty());
    }

    TEST(UIStringsTest, ResolvingNeverAddsToThePoolOfNames) {
        UIStrings strings = MakeTable();

        Resolve(strings, "{#never.interned.key.of.uistringstest}");

        EXPECT_FALSE(PoolString::Find(StringView{"never.interned.key.of.uistringstest"}).has_value());
    }

    TEST(UIStringsTest, ALanguageWithoutStringsIsRefusedAndTheOldOneKept) {
        UIStrings strings = MakeTable();
        strings.SetLanguage("ru"_intern);
        const uint64_t version = strings.GetVersion();

        EXPECT_FALSE(strings.SetLanguage("de"_intern));
        EXPECT_FALSE(strings.SetLanguage(PoolString{}));

        EXPECT_EQ(strings.GetLanguage(), "ru"_intern);
        EXPECT_EQ(strings.GetVersion(), version);
        EXPECT_FALSE(strings.HasLanguage("de"_intern));
        EXPECT_TRUE(strings.HasLanguage("ru"_intern));
    }

    TEST(UIStringsTest, ABadKeyOrLanguageIsRefused) {
        UIStrings strings;

        EXPECT_FALSE(strings.Set("en"_intern, "", "x"));
        EXPECT_FALSE(strings.Set("en"_intern, "a}b", "x"));
        EXPECT_FALSE(strings.Set(PoolString{}, "key", "x"));

        EXPECT_TRUE(strings.GetLanguages().empty());
        EXPECT_EQ(strings.GetVersion(), 0u);
    }

    TEST(UIStringsTest, TheLanguageViewNamesTheFirstLanguageThatIsSet) {
        UIStrings strings;

        strings.Set("en"_intern, "k", "one");
        strings.Set("ru"_intern, "k", "ru");

        EXPECT_EQ(strings.GetLanguageView().language, "en"_intern);
        EXPECT_EQ(strings.GetLanguageView().defaultLanguage, "en"_intern);
    }

    TEST(UIStringsTest, TheVersionGrowsOnAChangeOnly) {
        UIStrings strings;
        EXPECT_EQ(strings.GetVersion(), 0u);

        strings.Set("en"_intern, "k", "one");
        const uint64_t afterSet = strings.GetVersion();
        EXPECT_GT(afterSet, 0u);

        strings.Set("en"_intern, "k", "one");
        EXPECT_EQ(strings.GetVersion(), afterSet);

        strings.Set("en"_intern, "k", "two");
        const uint64_t afterChange = strings.GetVersion();
        EXPECT_GT(afterChange, afterSet);

        strings.Set("ru"_intern, "k", "ru");
        const uint64_t afterSecond = strings.GetVersion();

        EXPECT_TRUE(strings.SetLanguage("ru"_intern));
        const uint64_t afterSwitch = strings.GetVersion();
        EXPECT_GT(afterSwitch, afterSecond);

        EXPECT_TRUE(strings.SetLanguage("ru"_intern));
        EXPECT_EQ(strings.GetVersion(), afterSwitch);

        strings.SetDefaultLanguage("ru"_intern);
        const uint64_t afterDefault = strings.GetVersion();
        EXPECT_GT(afterDefault, afterSwitch);
        strings.SetDefaultLanguage("ru"_intern);
        EXPECT_EQ(strings.GetVersion(), afterDefault);

        strings.Clear();
        EXPECT_GT(strings.GetVersion(), afterDefault);
    }

    TEST(UIStringsTest, RemoveDropsOneStringOfOneLanguage) {
        UIStrings strings;
        strings.Set("en"_intern, "menu.start", "Start");
        strings.Set("ru"_intern, "menu.start", "Начать");
        strings.SetLanguage("ru"_intern);
        const uint64_t version = strings.GetVersion();

        EXPECT_TRUE(strings.Remove("ru"_intern, "menu.start"));
        EXPECT_GT(strings.GetVersion(), version);
        EXPECT_EQ(strings.Resolve("{#menu.start}"), "Start") << "the default language answers";
        EXPECT_EQ(strings.GetLanguage(), "ru"_intern) << "a language with no string left stays";

        const uint64_t after = strings.GetVersion();
        const String unknown = FreshText("strings.removed");
        EXPECT_FALSE(strings.Remove("ru"_intern, "menu.start"));
        EXPECT_FALSE(strings.Remove("de"_intern, "menu.start"));
        EXPECT_FALSE(strings.Remove("en"_intern, unknown));
        EXPECT_EQ(strings.GetVersion(), after);
        EXPECT_FALSE(PoolString::Find(unknown));
    }

    TEST(UIStringsTest, FindReferenceWalksTheReferencesAndSkipsLiteralBraces) {
        constexpr StringView kText = "{{#no}} {#a.b}: {score} {#} {#c}{#open";

        const auto first = UIStrings::FindReference(kText);
        ASSERT_TRUE(first);
        EXPECT_EQ(first->key, "a.b");
        EXPECT_EQ(kText.substr(first->begin, first->end - first->begin), "{#a.b}");

        const auto second = UIStrings::FindReference(kText, first->end);
        ASSERT_TRUE(second);
        EXPECT_EQ(second->key, "c");
        EXPECT_FALSE(UIStrings::FindReference(kText, second->end));
    }

    TEST(UIStringsTest, ClearDropsEverythingAndTheVersionNeverGoesBack) {
        UIStrings strings = MakeTable();
        strings.SetLanguage("ru"_intern);
        Resolve(strings, "{#missing}");
        const uint64_t before = strings.GetVersion();

        strings.Clear();

        EXPECT_TRUE(strings.GetLanguages().empty());
        EXPECT_TRUE(strings.GetMissing().empty());
        EXPECT_TRUE(strings.GetDefaultLanguage().Empty());
        EXPECT_TRUE(strings.GetLanguage().Empty());
        EXPECT_FALSE(strings.Find("menu.start").has_value());
        EXPECT_GT(strings.GetVersion(), before);

        strings.Clear();
        EXPECT_GT(strings.GetVersion(), before + 1);
    }

    TEST(UIStringsTest, ChangingTheDefaultLanguageMovesTheEffectiveOneUntilALanguageIsPicked) {
        UIStrings strings = MakeTable();

        strings.SetDefaultLanguage("ru"_intern);
        EXPECT_EQ(strings.GetLanguage(), "ru"_intern);
        EXPECT_EQ(Require(strings.Find("menu.start")), "Начать");

        strings.SetLanguage("en"_intern);
        strings.SetDefaultLanguage("ru"_intern);
        EXPECT_EQ(strings.GetLanguage(), "en"_intern);
    }

    TEST(UIStringsTest, ResolveReplacesEveryReference) {
        UIStrings strings = MakeTable();

        EXPECT_EQ(Resolve(strings, "{#menu.start}"), "Start");
        EXPECT_EQ(Resolve(strings, "{#menu.start}/{#menu.quit}"), "Start/Quit");
        EXPECT_EQ(Resolve(strings, "[ {#menu.start} ] and ({#menu.quit})"), "[ Start ] and (Quit)");
        EXPECT_EQ(Resolve(strings, "plain text"), "plain text");
        EXPECT_EQ(Resolve(strings, ""), "");

        strings.SetLanguage("ru"_intern);
        EXPECT_EQ(Resolve(strings, "{#menu.start}: {#menu.quit}"), "Начать: Quit");
    }

    TEST(UIStringsTest, ResolveIntoTheScratchArenaGivesWhatTheValueFormGives) {
        UIStrings strings = MakeTable();
        strings.Set("en"_intern, "score.title", "Score");
        UIStrings valueForm = MakeTable();
        valueForm.Set("en"_intern, "score.title", "Score");

        for (const char* text : {"{#menu.start}/{#menu.quit}", "{#score.title}: {score}", "{{#menu.start}}", "{{ {#menu.start} }}", "{#menu.start", "{#}", "plain", "", "{#menu.options}"}) {
            const ScratchScope scratch;
            ArenaString out;
            strings.Resolve(text, out);
            EXPECT_EQ(StringView(out.data(), out.size()), StringView(Resolve(valueForm, text))) << text;
        }
        EXPECT_EQ(strings.GetMissing().size(), valueForm.GetMissing().size());
    }

    TEST(UIStringsTest, ResolveIntoTheScratchArenaRecordsAMissingKeyOnceAndReplacesWhatTheBufferHeld) {
        UIStrings strings = MakeTable();

        const ScratchScope scratch;
        ArenaString out("something that was there before");
        strings.Resolve("{#menu.options}", out);
        EXPECT_EQ(StringView(out.data(), out.size()), "menu.options");
        strings.Resolve("{#menu.options}", out);
        EXPECT_EQ(StringView(out.data(), out.size()), "menu.options");
        EXPECT_EQ(strings.GetMissing().size(), 1u);
    }

    TEST(UIStringsTest, VariablesAndEscapesAreLeftForTheVariableStep) {
        UIStrings strings = MakeTable();
        strings.Set("en"_intern, "score.title", "Score");

        EXPECT_EQ(Resolve(strings, "{#score.title}: {score}"), "Score: {score}");
        EXPECT_EQ(Resolve(strings, "{{#menu.start}}"), "{{#menu.start}}");
        EXPECT_EQ(Resolve(strings, "{{ {#menu.start} }}"), "{{ Start }}");

        UIVars vars;
        vars.Set("score"_intern, 120);
        EXPECT_EQ(vars.Expand(Resolve(strings, "{{#menu.start}}")), "{#menu.start}");
        EXPECT_EQ(vars.Expand(Resolve(strings, "{#score.title}: {score}")), "Score: 120");
    }

    TEST(UIStringsTest, AStringIsNotResolvedAgainAndKeepsItsVariables) {
        UIStrings strings;
        strings.Set("en"_intern, "a", "see {#b}");
        strings.Set("en"_intern, "b", "bee");
        strings.Set("en"_intern, "points", "{score} points {{x}}");

        EXPECT_EQ(Resolve(strings, "{#a}"), "see {#b}");
        EXPECT_EQ(Resolve(strings, "{#points}"), "{score} points {{x}}");

        UIVars vars;
        vars.Set("score"_intern, 7);
        EXPECT_EQ(vars.Expand(Resolve(strings, "{#points}")), "7 points {x}");
        EXPECT_TRUE(strings.GetMissing().empty());
    }

    TEST(UIStringsTest, AReferenceInsideAStringIsReadAsAVariableByTheVariableStepSoALiteralOneIsDoubled) {
        UIStrings strings;
        strings.Set("en"_intern, "a", "see {#b}");
        strings.Set("en"_intern, "literal", "see {{#b}}");
        strings.Set("en"_intern, "b", "bee");
        UIVars vars;

        // `{#b}` left in a string is not a second string step: `UIVars::Expand` reads it as the variable named "#b", which nobody set, so it ends as nothing
        EXPECT_EQ(vars.Expand(Resolve(strings, "{#a}")), "see ");
        vars.Set("#b"_intern, "the variable");
        EXPECT_EQ(vars.Expand(Resolve(strings, "{#a}")), "see the variable");

        // a translation that wants the literal text `{#b}` writes it with doubled braces
        EXPECT_EQ(vars.Expand(Resolve(strings, "{#literal}")), "see {#b}");
    }

    TEST(UIStringsTest, AnUnclosedOrEmptyReferenceStaysAsWritten) {
        UIStrings strings = MakeTable();

        EXPECT_EQ(Resolve(strings, "{#menu.start"), "{#menu.start");
        EXPECT_EQ(Resolve(strings, "a {# b"), "a {# b");
        EXPECT_EQ(Resolve(strings, "{#}"), "{#}");
        EXPECT_EQ(Resolve(strings, "{#} {#menu.start}"), "{#} Start");
        EXPECT_EQ(Resolve(strings, "{menu.start}"), "{menu.start}");
        EXPECT_EQ(Resolve(strings, "#menu.start}"), "#menu.start}");
        EXPECT_TRUE(strings.GetMissing().empty());
    }

    TEST(UIStringsTest, KeysWithDotsAndTextsInOtherScriptsWork) {
        UIStrings strings;
        strings.Set("ru"_intern, "settings.sound.title", "Звук и музыка");
        strings.Set("ru"_intern, "ключ", "значение");
        strings.Set("ru"_intern, "empty", "");

        EXPECT_EQ(Resolve(strings, "{#settings.sound.title}!"), "Звук и музыка!");
        EXPECT_EQ(Resolve(strings, "{#ключ}"), "значение");
        EXPECT_EQ(Resolve(strings, "[{#empty}]"), "[]");
        EXPECT_TRUE(strings.GetMissing().empty());
    }

    TEST(UIStringsTest, HasReferencesIsACheapPreCheck) {
        EXPECT_TRUE(UIStrings::HasReferences("{#a}"));
        EXPECT_TRUE(UIStrings::HasReferences("x {#a.b} y"));
        EXPECT_TRUE(UIStrings::HasReferences("{{ {#a}"));
        EXPECT_FALSE(UIStrings::HasReferences(""));
        EXPECT_FALSE(UIStrings::HasReferences("plain"));
        EXPECT_FALSE(UIStrings::HasReferences("{score}"));
        EXPECT_FALSE(UIStrings::HasReferences("{{#a}}"));
        EXPECT_FALSE(UIStrings::HasReferences("{#a"));
        EXPECT_FALSE(UIStrings::HasReferences("{#}"));
        EXPECT_FALSE(UIStrings::HasReferences("#a}"));
    }

    TEST(UIStringsTest, TheNumberOfTheVariableChoosesTheFormOfEachLanguage) {
        UIStrings strings;
        AddPoints(strings);

        EXPECT_EQ(Points(strings, "1"), "1 point");
        EXPECT_EQ(Points(strings, "2"), "2 points");

        ASSERT_TRUE(strings.SetLanguage("ru"_intern));
        EXPECT_EQ(Points(strings, "1"), "1 очко");
        EXPECT_EQ(Points(strings, "2"), "2 очка");
        EXPECT_EQ(Points(strings, "5"), "5 очков");
        EXPECT_EQ(Points(strings, "11"), "11 очков");
        EXPECT_EQ(Points(strings, "21"), "21 очко");
        EXPECT_TRUE(strings.GetMissing().empty());
    }

    TEST(UIStringsTest, NoNumberTakesTheOtherForm) {
        UIStrings strings;
        AddPoints(strings);
        ASSERT_TRUE(strings.SetLanguage("ru"_intern));
        UIVars vars;
        vars.Set("n"_intern, "abc");

        EXPECT_EQ(strings.Resolve("{#points|n}", vars), "{n} очка");
        EXPECT_EQ(strings.Resolve("{#points|nobody.set.this.uistringstest}", vars), "{n} очка");
        EXPECT_EQ(strings.Resolve("{#points}", vars), "{n} очка");
        EXPECT_EQ(strings.Resolve("{#points|n}"), "{n} очка");
        EXPECT_EQ(Require(strings.Find("points")), "{n} очка");
        EXPECT_FALSE(PoolString::Find(StringView{"nobody.set.this.uistringstest"}).has_value());
        EXPECT_TRUE(strings.GetMissing().empty());
    }

    TEST(UIStringsTest, ALanguageWithoutTheFormFallsBackToTheDefaultOneAndThenToTheKey) {
        UIStrings strings;
        strings.SetPlural("en"_intern, "points", UIPluralCategory::Other, "{n} points");
        strings.SetPlural("ru"_intern, "points", UIPluralCategory::One, "{n} очко");
        ASSERT_TRUE(strings.SetLanguage("ru"_intern));

        EXPECT_EQ(Points(strings, "1"), "1 очко");
        EXPECT_EQ(Points(strings, "2"), "2 points") << "English chooses by its own rules: 2 is `other` there";
        EXPECT_TRUE(strings.GetMissing().empty());

        EXPECT_EQ(Points(strings, "1.0"), "1.0 points") << "a fraction digit makes it `other`, which Russian lacks here";
        strings.Remove("en"_intern, "points");
        EXPECT_EQ(Points(strings, "2"), "points");
        EXPECT_EQ(Points(strings, "5"), "points");
        ASSERT_EQ(strings.GetMissing().size(), 1u);
        EXPECT_EQ(strings.GetMissing()[0].language, "ru"_intern);
        EXPECT_EQ(strings.GetMissing()[0].key, "points");
    }

    TEST(UIStringsTest, ALanguageWithUnknownRulesNeverAnswersWithForms) {
        UIStrings strings;
        strings.Set("en"_intern, "points", "points: {n}");
        strings.SetPlural("tlh"_intern, "points", UIPluralCategory::One, "wa' {n}");
        strings.SetPlural("tlh"_intern, "points", UIPluralCategory::Other, "{n}");
        ASSERT_TRUE(strings.SetLanguage("tlh"_intern));

        EXPECT_EQ(Points(strings, "1"), "points: 1");
        EXPECT_EQ(Require(strings.Find("points")), "points: {n}");
    }

    TEST(UIStringsTest, APlainStringAnswersEveryNumber) {
        UIStrings strings;
        strings.Set("ru"_intern, "points", "Очки: {n}");

        EXPECT_EQ(Points(strings, "1"), "Очки: 1");
        EXPECT_EQ(Points(strings, "5"), "Очки: 5");
    }

    TEST(UIStringsTest, AFormReplacesAPlainTextAndAPlainTextReplacesTheForms) {
        UIStrings strings;
        strings.Set("en"_intern, "points", "points");
        const uint64_t plain = strings.GetVersion();

        EXPECT_TRUE(strings.SetPlural("en"_intern, "points", UIPluralCategory::One, "point"));
        const uint64_t plural = strings.GetVersion();
        EXPECT_GT(plural, plain);
        EXPECT_FALSE(strings.Find("points").has_value()) << "no `other` form, and the plain text is gone";
        EXPECT_TRUE(strings.SetPlural("en"_intern, "points", UIPluralCategory::One, "point"));
        EXPECT_EQ(strings.GetVersion(), plural);
        EXPECT_FALSE(strings.SetPlural("en"_intern, "a|b", UIPluralCategory::One, "x"));
        EXPECT_EQ(strings.GetVersion(), plural);

        EXPECT_TRUE(strings.Set("en"_intern, "points", "points"));
        EXPECT_GT(strings.GetVersion(), plural);
        EXPECT_EQ(Points(strings, "1"), "points");

        strings.SetPlural("en"_intern, "points", UIPluralCategory::Other, "many points");
        EXPECT_TRUE(strings.Remove("en"_intern, "points"));
        EXPECT_FALSE(strings.Find("points").has_value());
    }

    TEST(UIStringsTest, AReferenceWithAnEmptyKeyOrParameterStaysAsWritten) {
        constexpr StringView kText = "{#|x} {#k|} {{#k|x}} {#k|x}";

        const auto only = UIStrings::FindReference(kText);
        ASSERT_TRUE(only);
        EXPECT_EQ(only->key, "k");
        EXPECT_EQ(only->parameter, "x");
        EXPECT_EQ(kText.substr(only->begin), "{#k|x}");

        UIStrings strings;
        strings.Set("en"_intern, "k", "word");
        EXPECT_EQ(strings.Resolve(kText), "{#|x} {#k|} {{#k|x}} word");
        EXPECT_TRUE(strings.GetMissing().empty());
    }

    TEST(UIStringsTest, AWarmFrameWithAChangingCountAllocatesNothing) {
        UIStrings strings;
        AddPoints(strings);
        ASSERT_TRUE(strings.SetLanguage("ru"_intern));
        UIVars vars;
        vars.Set("n"_intern, "1");
        const auto frame = [&] {
            for (const char* number : {"1", "2", "5", "21"}) {
                vars.Set("n"_intern, StringView(number));
                const ScratchScope scratch;
                ArenaString out;
                strings.Resolve("{#points|n} / {#missing|n}", vars, out);
                EXPECT_FALSE(out.empty());
            }
        };
        frame();  // the first miss of a key records it

        ExpectNoAllocations(frame);
    }

    TEST(UIStringsTest, LoadFromXmlReadsPluralForms) {
        UIStrings strings;

        const auto problems = LoadTableXml(strings, R"(
            <UIStrings>
                <language id="en"><string key="points" one="{n} point" other="{n} points"/></language>
                <language id="ru"><string key="points" one="{n} очко" few="{n} очка" many="{n} очков" other="{n} очка"/></language>
                <language id="ar"><string key="points" zero="z" one="o" two="t" few="f" many="m" other="r"/></language>
            </UIStrings>)");

        EXPECT_TRUE(problems.empty());
        EXPECT_EQ(Points(strings, "2"), "2 points");
        strings.SetLanguage("ru"_intern);
        EXPECT_EQ(Points(strings, "5"), "5 очков");
        strings.SetLanguage("ar"_intern);
        EXPECT_EQ(Points(strings, "0") + Points(strings, "1") + Points(strings, "2") + Points(strings, "3") + Points(strings, "11") + Points(strings, "100"), "zotfmr");
    }

    TEST(UIStringsTest, LoadFromXmlReportsTheProblemsOfPluralStrings) {
        UIStrings strings;

        const auto problems = LoadTableXml(strings, R"(
            <UIStrings>
                <language id="en">
                    <string key="both" text="plain" other="form"/>
                    <string key="twice" one="first"/>
                    <string key="twice" text="second"/>
                    <string key="bad|key" text="x"/>
                </language>
                <language id="tlh"><string key="points" other="{n}"/></language>
            </UIStrings>)");

        EXPECT_EQ(problems.size(), 4u) << problems.size();
        EXPECT_TRUE(Mentions(problems, "'both' has both a text and forms"));
        EXPECT_TRUE(Mentions(problems, "'twice' is set twice"));
        EXPECT_TRUE(Mentions(problems, "'bad|key'"));
        EXPECT_TRUE(Mentions(problems, "'points' has forms, and the plural rules"));
        EXPECT_EQ(Require(strings.Find("both")), "form");
        EXPECT_FALSE(strings.Find("twice").has_value());
    }

    TEST(UIStringsTest, LoadFromXmlReadsLanguagesAndTheDefault) {
        UIStrings strings;

        const auto problems = LoadTableXml(strings, R"(
            <UIStrings default="ru">
                <language id="en"><string key="menu.start" text="Start"/><string key="menu.quit" text="Quit"/></language>
                <language id="ru"><string key="menu.start" text="Начать"/></language>
            </UIStrings>)");

        EXPECT_TRUE(problems.empty());
        EXPECT_EQ(strings.GetDefaultLanguage(), "ru"_intern);
        EXPECT_EQ(strings.GetLanguage(), "ru"_intern);
        ASSERT_EQ(strings.GetLanguages().size(), 2u);
        EXPECT_EQ(Require(strings.Find("menu.start")), "Начать");
        EXPECT_FALSE(strings.Find("menu.quit").has_value());  // only "en" has it, and "en" is neither the current nor the default language
        EXPECT_TRUE(strings.SetLanguage("en"_intern));
        EXPECT_EQ(Require(strings.Find("menu.start")), "Start");
    }

    TEST(UIStringsTest, LoadFromXmlWithoutADefaultTakesTheFirstLanguage) {
        UIStrings strings;

        const auto problems = LoadTableXml(strings, R"(<UIStrings><language id="de"><string key="k" text="Ja"/></language><language id="en"><string key="k" text="Yes"/></language></UIStrings>)");

        EXPECT_TRUE(problems.empty());
        EXPECT_EQ(strings.GetDefaultLanguage(), "de"_intern);
        EXPECT_EQ(Require(strings.Find("k")), "Ja");
    }

    TEST(UIStringsTest, LoadFromXmlReportsEveryKindOfProblemAndKeepsTheRest) {
        UIStrings strings;

        const auto problems = LoadTableXml(strings, R"(
            <UIStrings default="fr">
                <language id="en">
                    <string key="ok" text="fine"/>
                    <string key="dup" text="first"/>
                    <string key="dup" text="second"/>
                    <string text="no key"/>
                    <string key="" text="empty key"/>
                    <string key="notext"/>
                    <string key="bad}key" text="x"/>
                    <word key="k" text="not a string"/>
                </language>
                <language><string key="orphan" text="x"/></language>
                <language id="empty"/>
                <region id="x"/>
            </UIStrings>)");

        EXPECT_EQ(problems.size(), 10u) << problems.size();
        EXPECT_TRUE(Mentions(problems, "'dup' is set twice"));
        EXPECT_TRUE(Mentions(problems, "has no key"));
        EXPECT_TRUE(Mentions(problems, "'notext' has no text"));
        EXPECT_TRUE(Mentions(problems, "'bad}key'"));
        EXPECT_TRUE(Mentions(problems, "unknown element 'word'"));
        EXPECT_TRUE(Mentions(problems, "has no id"));
        EXPECT_TRUE(Mentions(problems, "'empty' has no strings"));
        EXPECT_TRUE(Mentions(problems, "unknown element: region"));
        EXPECT_TRUE(Mentions(problems, "default language 'fr'"));

        EXPECT_EQ(Require(strings.Find("ok")), "fine");
        EXPECT_EQ(Require(strings.Find("dup")), "first");
        EXPECT_FALSE(strings.Find("orphan").has_value());
        EXPECT_FALSE(strings.Find("k").has_value());
        EXPECT_EQ(strings.GetLanguages().size(), 1u);
        EXPECT_EQ(strings.GetDefaultLanguage(), "en"_intern);
    }

    TEST(UIStringsTest, LoadFromXmlOfAnEmptyNodeAddsNothing) {
        UIStrings strings;

        EXPECT_TRUE(strings.LoadFromXml(XmlNode{}).empty());
        EXPECT_TRUE(LoadTableXml(strings, "<UIStrings/>").empty());
        EXPECT_TRUE(strings.GetLanguages().empty());
        EXPECT_EQ(strings.GetVersion(), 0u);
    }

    TEST(UIStringsTest, LoadFromXmlAddsToWhatTheTableHolds) {
        UIStrings strings = MakeTable();

        const auto problems = LoadTableXml(strings, R"(<UIStrings><language id="en"><string key="menu.start" text="Go"/><string key="extra" text="More"/></language></UIStrings>)");

        EXPECT_EQ(problems.size(), 1u);  // "menu.start" is set twice: the table's value stays
        EXPECT_EQ(Require(strings.Find("menu.start")), "Start");
        EXPECT_EQ(Require(strings.Find("extra")), "More");
    }

    TEST(UIStringsTest, TheXmlTextMayHoldVariablesEscapesAndLineBreaks) {
        UIStrings strings;
        LoadTableXml(strings, R"(<UIStrings><language id="en"><string key="k" text="{score} &amp; {{x}}&#10;next"/></language></UIStrings>)");

        EXPECT_EQ(Require(strings.Find("k")), "{score} & {{x}}\nnext");
    }

    // ---- the table of the core services ----------------------------------------------------------------------------------

    class UIStringsServiceTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void TearDown() override {
            CoreManager::GetUIStrings().Clear();  // the table is global
        }
    };

    TEST_F(UIStringsServiceTest, ALabelWithAPluralReferenceFollowsTheVariableAndTheLanguage) {
        UIStrings& strings = CoreManager::GetUIStrings();
        UIVars& vars = CoreManager::GetUIVars();
        AddPoints(strings);
        UITextPainter painter;

        vars.Set("n"_intern, 1);
        EXPECT_EQ(painter.GetDisplayText("{#points|n}"), "1 point");
        vars.Set("n"_intern, 5);
        EXPECT_EQ(painter.GetDisplayText("{#points|n}"), "5 points");
        ASSERT_TRUE(strings.SetLanguage("ru"_intern));
        EXPECT_EQ(painter.GetDisplayText("{#points|n}"), "5 очков");

        vars.Remove("n"_intern);
    }

    TEST_F(UIStringsServiceTest, TheCoreManagerHoldsAnEmptyTableWhenNoGameShipsOne) {
        UIStrings& strings = CoreManager::GetUIStrings();
        strings.Clear();

        EXPECT_TRUE(strings.GetLanguages().empty());
        EXPECT_TRUE(strings.GetLanguage().Empty());
        EXPECT_EQ(&strings, &CoreManager::GetUIStrings());

        UIStrings loaded;
        loaded.Initialize();  // no UIStrings config is mounted: an empty table, no warning
        EXPECT_TRUE(loaded.GetLanguages().empty());

        strings.Set("en"_intern, "k", "v");
        EXPECT_EQ(Require(CoreManager::GetUIStrings().Find("k")), "v");
    }

}  // namespace BECore::Tests
