#include <BECore/PoolString/PoolString.h>
#include <BECore/UI/UIVars.h>
#include <Common/AllocCheck.h>
#include <Common/FreshText.h>
#include <Common/Printers.h>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        String Expand(const UIVars& vars, const char* text) {
            return vars.Expand(text);
        }

    }  // namespace

    TEST(UIVarsTest, ASetValueCanBeRead) {
        UIVars vars;
        EXPECT_FALSE(vars.Has("score"_intern));
        EXPECT_EQ(vars.Get("score"_intern), "");

        vars.Set("score"_intern, "120");
        EXPECT_TRUE(vars.Has("score"_intern));
        EXPECT_EQ(vars.Get("score"_intern), "120");

        vars.Set("score"_intern, "130");
        EXPECT_EQ(vars.Get("score"_intern), "130");
    }

    TEST(UIVarsTest, NumbersAreWrittenLikeFormatWritesThem) {
        UIVars vars;
        vars.Set("int"_intern, 120);
        vars.Set("float"_intern, 0.5f);
        vars.Set("negative"_intern, -3);
        vars.Set("flag"_intern, true);

        EXPECT_EQ(vars.Get("int"_intern), "120");
        EXPECT_EQ(vars.Get("float"_intern), "0.5");
        EXPECT_EQ(vars.Get("negative"_intern), "-3");
        EXPECT_EQ(vars.Get("flag"_intern), "true");
    }

    TEST(UIVarsTest, TheVersionGrowsOnlyWhenSomethingChanged) {
        UIVars vars;
        const uint64_t start = vars.GetVersion();

        vars.Set("a"_intern, "1");
        const uint64_t afterFirst = vars.GetVersion();
        EXPECT_GT(afterFirst, start);

        vars.Set("a"_intern, "1");  // the same value: nothing for a label to do
        EXPECT_EQ(vars.GetVersion(), afterFirst);

        vars.Set("a"_intern, "2");
        const uint64_t afterChange = vars.GetVersion();
        EXPECT_GT(afterChange, afterFirst);

        EXPECT_FALSE(vars.Remove("missing"_intern));
        EXPECT_EQ(vars.GetVersion(), afterChange);
        EXPECT_TRUE(vars.Remove("a"_intern));
        EXPECT_GT(vars.GetVersion(), afterChange);
        EXPECT_FALSE(vars.Has("a"_intern));
    }

    TEST(UIVarsTest, ClearDropsEverythingAndTheVersionKeepsGrowing) {
        UIVars vars;
        vars.Set("a"_intern, "1");
        vars.Set("b"_intern, "2");
        const uint64_t before = vars.GetVersion();

        vars.Clear();

        EXPECT_FALSE(vars.Has("a"_intern));
        EXPECT_FALSE(vars.Has("b"_intern));
        EXPECT_GT(vars.GetVersion(), before) << "a label that showed the old values must notice";
    }

    TEST(UIVarsTest, PlaceholdersAreReplaced) {
        UIVars vars;
        vars.Set("score"_intern, 120);
        vars.Set("best"_intern, "300");

        EXPECT_EQ(Expand(vars, "Score: {score}"), "Score: 120");
        EXPECT_EQ(Expand(vars, "{score}/{best}"), "120/300");
        EXPECT_EQ(Expand(vars, "{score}{best}"), "120300");
        EXPECT_EQ(Expand(vars, "no placeholders"), "no placeholders");
        EXPECT_EQ(Expand(vars, ""), "");
    }

    TEST(UIVarsTest, AnUnsetVariableIsEmpty) {
        UIVars vars;
        EXPECT_EQ(Expand(vars, "Score: {score}!"), "Score: !");
        EXPECT_EQ(Expand(vars, "{}"), "");
    }

    TEST(UIVarsTest, DoubledBracesAreLiteral) {
        UIVars vars;
        vars.Set("a"_intern, "X");

        EXPECT_EQ(Expand(vars, "{{a}}"), "{a}");
        EXPECT_EQ(Expand(vars, "{{{a}}}"), "{X}");
        EXPECT_EQ(Expand(vars, "a }} b"), "a } b");
    }

    TEST(UIVarsTest, AnUnclosedBraceStaysAsItIs) {
        UIVars vars;
        vars.Set("a"_intern, "X");

        EXPECT_EQ(Expand(vars, "open { brace"), "open { brace");
        EXPECT_EQ(Expand(vars, "{a"), "{a");
        EXPECT_EQ(Expand(vars, "a} lone"), "a} lone");
    }

    TEST(UIVarsTest, TextInAnyScriptPasses) {
        UIVars vars;
        vars.Set("name"_intern, "Мир");

        EXPECT_EQ(Expand(vars, "Привет, {name}!"), "Привет, Мир!");
    }

    TEST(UIVarsTest, ExpandIntoABufferGivesWhatTheValueFormGives) {
        UIVars vars;
        vars.Set("a"_intern, "X");
        vars.Set("name"_intern, "Мир");

        String out;
        for (const char* text : {"{a}", "{{a}}", "{{{a}}}", "a }} b", "open { brace", "{a", "a} lone", "{unknown} x", "{}", "Привет, {name}!", "plain", ""}) {
            vars.Expand(text, out);
            EXPECT_EQ(out, vars.Expand(text)) << text;
        }
    }

    TEST(UIVarsTest, ExpandIntoABufferReplacesWhatItHeld) {
        UIVars vars;
        vars.Set("a"_intern, "X");

        String out = "a much longer text that was there before";
        vars.Expand("{a}", out);
        EXPECT_EQ(out, "X");
        vars.Expand("", out);
        EXPECT_TRUE(out.empty());
    }

    TEST(UIVarsTest, ACountIsTheSumOfANameAndEverythingBelowItsDot) {
        UIVars vars;
        vars.Set("badge.heroes"_intern, 2);
        vars.Set("badge.heroes.warrior"_intern, 3);
        vars.Set("badge.heroes.mage.new"_intern, 4);
        vars.Set("badge.heroesX"_intern, 100);
        vars.Set("badge.hero"_intern, 1000);

        EXPECT_EQ(vars.CountUnder("badge.heroes"_intern), 9u);
        EXPECT_EQ(vars.CountUnder("badge.hero"_intern), 1000u) << "a prefix ends at a dot";
        EXPECT_EQ(vars.CountUnder("badge"_intern), 1109u);
        EXPECT_EQ(vars.CountUnder("badge.heroes.warrior"_intern), 3u);
        EXPECT_EQ(vars.CountUnder("shop"_intern), 0u);
        EXPECT_EQ(vars.CountUnder(PoolString{}), 0u);
    }

    TEST(UIVarsTest, OnlyFiniteNumbersOfOneOrMoreAreCounted) {
        UIVars vars;
        const PoolString badge = "badge"_intern;
        for (const char* value : {"", "new", "-5", "0", "0.9", "nan", "inf", "12abc"}) {
            vars.Set("badge.item"_intern, value);
            EXPECT_EQ(vars.CountUnder(badge), 0u) << value;
        }
        vars.Set("badge.item"_intern, "2.9");
        EXPECT_EQ(vars.CountUnder(badge), 2u) << "the whole part";

        vars.Set("badge.item"_intern, "1e300");
        EXPECT_EQ(vars.CountUnder(badge), std::numeric_limits<uint32_t>::max());
        vars.Set("badge.other"_intern, "4000000000");
        EXPECT_EQ(vars.CountUnder(badge), std::numeric_limits<uint32_t>::max()) << "saturates, never wraps";
    }

    TEST(UIVarsTest, CountingAllocatesNothing) {
        UIVars vars;
        vars.Set("badge.heroes.warrior"_intern, 3);
        vars.Set("title"_intern, "a text long enough to live outside the small buffer of a string");
        const PoolString badge = "badge"_intern;

        uint32_t count = 0;
        ExpectNoAllocations([&] { count = vars.CountUnder(badge); });
        EXPECT_EQ(count, 3u);
    }

    TEST(UIVarsTest, ExpandIntoAWarmBufferAllocatesNothing) {
        UIVars vars;
        vars.Set("score"_intern, "1000000");
        String out;
        vars.Expand("Score: {score} of {score} points in this round", out);

        ExpectNoAllocations([&] {
            for (const char* value : {"1", "22", "333", "1000000"}) {
                vars.Set("score"_intern, value);
                vars.Expand("Score: {score} of {score} points in this round", out);
            }
        });
    }

    TEST(UIVarsTest, OnlyATextWithBracesNeedsExpanding) {
        EXPECT_FALSE(UIVars::HasPlaceholders("plain"));
        EXPECT_TRUE(UIVars::HasPlaceholders("Score: {score}"));
        EXPECT_TRUE(UIVars::HasPlaceholders("{{literal}}"));
    }

    TEST(UIVarsTest, ANameNobodyEverSetIsNotInternedByExpandingIt) {
        UIVars vars;
        vars.Set("known_var"_intern, "yes");
        const String stranger = FreshText("expand_stranger");
        const size_t before = PoolString::GetStats().stringCount;

        EXPECT_EQ(vars.Expand(Format("<{{{}}}> {{known_var}}", stranger)), "<> yes");
        EXPECT_EQ(PoolString::GetStats().stringCount, before);
        EXPECT_FALSE(PoolString::Find(stranger).has_value());
    }

}  // namespace BECore::Tests
