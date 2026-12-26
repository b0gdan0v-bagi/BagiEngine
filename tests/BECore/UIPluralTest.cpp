// The samples are CLDR's cardinal ones, taken at the borders of each rule.

#include <BECore/UI/UIPlural.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// The numbers of one language, space separated, by category: zero, one, two, few, many, other. A category the language has none of is empty
        struct Samples {
            const char* language;
            Array<const char*, 6> numbers;
        };

        constexpr Samples kSamples[] = {
            {"ja", {"", "", "", "", "", "0 1 2 5 1.0 1.5 1000000"}},
            {"en", {"", "1 -1 +1", "", "", "", "0 2 11 21 101 1.0 1.5 0.1 1000001"}},
            {"bg", {"", "1 1.0 -1", "", "", "", "0 2 11 21 0.1 1.5"}},
            {"da", {"", "1 1.0 0.1 0.5 1.6", "", "", "", "0 0.0 2 2.0 2.4 11"}},
            {"es", {"", "1 1.0", "", "", "1000000 2000000 123456789000000", "0 2 16 100 1.1 1000000.0 1000001 1500000"}},
            {"it", {"", "1", "", "", "1000000 5000000", "0 2 16 100 1.0 1.1 1000000.0 1100000"}},
            {"pt-PT", {"", "1", "", "", "1000000", "0 2 0.0 0.5 1.0 100000"}},
            {"fr", {"", "0 1 0.0 0.5 1.0 1.9", "", "", "1000000 3000000", "2 17 100 2.0 2.5 1000000.0 1000001"}},
            {"pt", {"", "0 1 1.5", "", "", "1000000", "2 100 2.0"}},
            {"ru", {"", "1 21 31 101 1001 -21 1000001", "", "2 3 4 22 24 102 -3", "0 5 9 10 11 12 14 19 20 25 100 111 112 1000000 123456789012345678901234567890", "0.0 1.0 1.5 2.0 5.0 21.0"}},
            {"uk", {"", "1 21", "", "2 24", "0 11 14 15", "1.5"}},
            {"be", {"", "1 21 101 1.0 21.0", "", "2 4 22 2.0", "0 5 11 12 14 20 111 5.0", "0.5 1.5 2.1 11.5"}},
            {"pl", {"", "1", "", "2 3 4 22 24 102", "0 5 9 10 11 12 14 15 19 20 21 25 101 111 112 1000000", "0.0 1.0 1.5 2.0"}},
            {"cs", {"", "1", "", "2 3 4", "0.0 1.0 1.5 2.0", "0 5 11 12 22 101 1000001 1000002"}},
            {"sk", {"", "1", "", "2 4", "1.1", "0 5 24"}},
            {"hr", {"", "1 21 101 0.1 1.1 2.1 0.21", "", "2 3 4 22 24 0.2 0.4 1.2 0.23", "", "0 5 9 11 12 14 19 111 0.0 1.0 0.5 0.11 0.12 1.10"}},
            {"sr", {"", "1 31", "", "2 34", "", "0 11 13"}},
            {"bs", {"", "1", "", "4", "", "5 12"}},
            {"sl", {"", "1 101 201 1000001", "2 102 202", "3 4 103 104 0.0 1.5 2.0", "", "0 5 6 11 12 100 105 1000000"}},
            {"lt", {"", "1 21 101 1.0 21.0", "", "2 9 22 29 102 2.0", "0.1 0.5 1.5 10.1", "0 10 11 19 20 30 111 10.0 11.0"}},
            {"lv", {"0 10 11 19 20 30 111 0.0 10.0 11.0 0.11 1.19", "1 21 101 1.0 0.1 1.1 0.01 2.21 0.101", "", "", "", "2 9 22 102 0.2 0.5 2.0 0.10"}},
            {"ro", {"", "1", "", "0 2 16 19 101 119 1001 0.0 1.0 1.5 20.5", "", "20 35 100 120 121 1000000"}},
            {"ar", {"0 0.0 0.00", "1 1.0", "2 2.0", "3 10 103 110 1003 3.0", "11 26 99 111 199 11.0", "100 101 102 200 202 1000000 0.1 1.5 10.1"}},
            {"he", {"", "1 0.5 0.0", "2", "", "", "0 3 10 11 20 100 1.0 1.5 2.0 2.5"}},
            {"hi", {"", "0 1 0.5 0.0 1.0", "", "", "", "2 10 1.5 2.0"}},
            {"fa", {"", "0 1", "", "", "", "2 17"}},
        };

        UIPluralCategory Categorize(StringView language, StringView number) {
            return UIPlural::Categorize(Require(UIPlural::FindRule(language)), number);
        }

    }  // namespace

    TEST(UIPluralTest, RussianAndEnglishCountPoints) {
        using enum UIPluralCategory;

        EXPECT_EQ(Categorize("ru", "1"), One);
        EXPECT_EQ(Categorize("ru", "2"), Few);
        EXPECT_EQ(Categorize("ru", "5"), Many);
        EXPECT_EQ(Categorize("ru", "11"), Many);
        EXPECT_EQ(Categorize("ru", "21"), One);
        EXPECT_EQ(Categorize("en", "1"), One);
        EXPECT_EQ(Categorize("en", "2"), Other);
    }

    TEST(UIPluralTest, EveryNumberOfTheSamplesHasItsCategoryAndARuleGivesNoOther) {
        for (const Samples& samples : kSamples) {
            const UIPluralRule rule = Require(UIPlural::FindRule(samples.language));
            UIPlural::Categories produced = 0;
            for (size_t category = 0; category < samples.numbers.size(); ++category) {
                StringView rest = samples.numbers[category];
                while (!rest.empty()) {
                    const size_t space = rest.find(' ');
                    const StringView number = rest.substr(0, space);
                    rest = space == StringView::npos ? StringView{} : rest.substr(space + 1);
                    const UIPluralCategory expected = static_cast<UIPluralCategory>(category);
                    EXPECT_EQ(UIPlural::Categorize(rule, number), expected) << samples.language << " " << String(number).c_str();
                    produced |= UIPlural::Bit(expected);
                }
            }
            EXPECT_EQ(UIPlural::GetCategories(rule), produced) << samples.language;
        }
    }

    TEST(UIPluralTest, ATextThatIsNoPlainDecimalNumberIsOther) {
        for (const char* text : {"", "-", "+", "abc", "1a", "a1", " 1", "1 ", "1.", ".1", "1..0", "1.0.0", "1,0", "21e0", "1e5", "0x1", "--1", "+-1"}) {
            EXPECT_EQ(Categorize("ru", text), UIPluralCategory::Other) << text;
        }
    }

    TEST(UIPluralTest, ALanguageIsFoundByItsWholeIdElseByItsFirstPart) {
        EXPECT_EQ(UIPlural::FindRule("EN"), UIPlural::FindRule("en"));
        EXPECT_EQ(UIPlural::FindRule("ru_RU"), UIPlural::FindRule("ru"));
        EXPECT_EQ(UIPlural::FindRule("zh-Hant-TW"), UIPlural::FindRule("zh"));
        EXPECT_EQ(UIPlural::FindRule("PT_pt"), UIPlural::FindRule("pt-PT"));
        EXPECT_EQ(UIPlural::FindRule("pt-BR"), UIPlural::FindRule("pt"));
        EXPECT_NE(UIPlural::FindRule("pt-PT"), UIPlural::FindRule("pt"));
    }

    TEST(UIPluralTest, AnUnknownLanguageHasNoRule) {
        for (const char* language : {"", "xx", "english", "e", "-en", "_", "tlh-KL"}) {
            EXPECT_FALSE(UIPlural::FindRule(language).has_value()) << language;
        }
    }

}  // namespace BECore::Tests
