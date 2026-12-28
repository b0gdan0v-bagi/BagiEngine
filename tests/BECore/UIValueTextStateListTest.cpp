#include <BECore/UI/UIValueText.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        Vector<UIText::StateVariablePart> PartsOf(StringView list) {
            Vector<UIText::StateVariablePart> parts;
            UIText::ForEachStateVariable(list, [&parts](const UIText::StateVariablePart& part) {
                parts.push_back(part);
                return true;
            });
            return parts;
        }

    }  // namespace

    TEST(UIValueTextStateListTest, PartsAreTrimmedAndBlankOnesSkipped) {
        const auto parts = PartsOf(" ;a : x ; \t;;b:y;");
        ASSERT_EQ(parts.size(), 2u);
        EXPECT_EQ(parts[0].part, "a : x");
        EXPECT_EQ(parts[0].state, "a");
        EXPECT_EQ(Require(parts[0].variable), "x");
        EXPECT_EQ(parts[1].state, "b");
        EXPECT_EQ(Require(parts[1].variable), "y");
    }

    TEST(UIValueTextStateListTest, NoColonIsNotAnEmptyVariable) {
        const auto parts = PartsOf("a;b: ;:x;c:d:e");
        ASSERT_EQ(parts.size(), 4u);
        EXPECT_FALSE(parts[0].variable.has_value());
        EXPECT_EQ(Require(parts[1].variable), "");
        EXPECT_EQ(parts[2].state, "");
        EXPECT_EQ(parts[3].state, "c");
        EXPECT_EQ(Require(parts[3].variable), "d:e");
    }

    TEST(UIValueTextStateListTest, FalseStopsTheList) {
        size_t visited = 0;
        UIText::ForEachStateVariable("a;b;c", [&visited](const UIText::StateVariablePart&) { return ++visited < 2; });
        EXPECT_EQ(visited, 2u);
    }

    TEST(UIValueTextStateListTest, HexByteTakesOnlyHexDigitsOfOneByte) {
        EXPECT_EQ(Require(UIText::ParseHexByte("00")), 0);
        EXPECT_EQ(Require(UIText::ParseHexByte("fF")), 255);
        for (const char* digits : {"", "g0", "1g", "-1", " 1", "100"}) {
            EXPECT_FALSE(UIText::ParseHexByte(digits).has_value()) << digits;
        }
    }

}  // namespace BECore::Tests
