#include <BECore/Utils/HexText.h>
#include <Common/Printers.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    TEST(HexTextTest, AppendsAWordWithItsLeadingZeros) {
        String text = "id-";
        AppendHexWord(text, 0x00ABCDEFu);
        AppendHexWord(text, 0xFFFFFFFFu);

        EXPECT_EQ(text, "id-00abcdefffffffff");
    }

    TEST(HexTextTest, RandomHexTakesOneWordOfTheSourceForEightDigits) {
        uint32_t next = 1;
        const auto source = [&next]() { return next++; };

        EXPECT_EQ(RandomHex(3, source), "000000010000000200000003");
        EXPECT_EQ(next, 4u);
        EXPECT_TRUE(RandomHex(0, source).empty());
    }

    TEST(HexTextTest, RandomHexOfTheSystemDiffersBetweenCalls) {
        const String first = RandomHex(4);

        EXPECT_TRUE(IsLowerHex(first, 32)) << first.c_str();
        EXPECT_NE(first, RandomHex(4));
    }

    TEST(HexTextTest, IsLowerHexWantsTheExactLengthAndLowerCase) {
        EXPECT_TRUE(IsLowerHex("09af", 4));
        EXPECT_TRUE(IsLowerHex("", 0));
        EXPECT_FALSE(IsLowerHex("09af", 3));
        EXPECT_FALSE(IsLowerHex("09af", 5));
        EXPECT_FALSE(IsLowerHex("09AF", 4));
        EXPECT_FALSE(IsLowerHex("09ag", 4));
        EXPECT_FALSE(IsLowerHex("09 f", 4));
    }

}  // namespace BECore::Tests
