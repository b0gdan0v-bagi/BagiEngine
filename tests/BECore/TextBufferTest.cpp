#include <Widgets/TextBuffer.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    TEST(TextBufferTest, ATextTheBufferHoldsIsNotWrittenAgain) {
        char buffer[8] = "rook";
        buffer[6] = 'x';
        EXPECT_FALSE(CopyTextToBuffer(buffer, "rook"));
        EXPECT_EQ(buffer[6], 'x');
        EXPECT_TRUE(CopyTextToBuffer(buffer, "pawn"));
        EXPECT_EQ(StringView(buffer), StringView("pawn"));
    }

    TEST(TextBufferTest, ALongTextIsCutBeforeTheCharacterThatDoesNotFitAndTerminated) {
        // Two bytes a letter: the third letter would leave one byte for two
        char buffer[6] = {'z', 'z', 'z', 'z', 'z', 'z'};
        buffer[5] = '\0';
        EXPECT_TRUE(CopyTextToBuffer(buffer, "\xD0\xB0\xD0\xB1\xD0\xB2"));
        EXPECT_EQ(StringView(buffer), StringView("\xD0\xB0\xD0\xB1"));
        char tight[4] = {};
        EXPECT_TRUE(CopyTextToBuffer(tight, "\xD0\xB0\xD0\xB1"));
        EXPECT_EQ(StringView(tight), StringView("\xD0\xB0"));
    }

}  // namespace BECore::Tests
