#include <BECore/Utils/WideText.h>
#include <gtest/gtest.h>

#ifdef _WIN32

#include <cwchar>

namespace BECore::Tests {

    TEST(WideTextTest, EmptyTextIsTheZeroAlone) {
        const WideText wide("");

        EXPECT_EQ(wide.Size(), 0u);
        EXPECT_EQ(wide.Get()[0], L'\0');
    }

    TEST(WideTextTest, ConvertsCyrillicAndASurrogatePair) {
        const WideText wide("Ёж\U0001F600");

        ASSERT_EQ(wide.Size(), 4u);
        EXPECT_EQ(std::wcscmp(wide.Get(), L"Ёж\U0001F600"), 0);
    }

    TEST(WideTextTest, TakesATextLongerThanItsInlineBuffer) {
        constexpr size_t kLength = 1000;
        const String text(kLength, 'a');
        const WideText wide(text);

        ASSERT_EQ(wide.Size(), kLength);
        EXPECT_EQ(wide.Get()[kLength - 1], L'a');
        EXPECT_EQ(wide.Get()[kLength], L'\0');
    }

}  // namespace BECore::Tests

#endif
