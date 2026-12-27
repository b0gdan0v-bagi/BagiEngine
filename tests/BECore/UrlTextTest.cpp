#include <BECore/Text/UrlText.h>
#include <Common/Printers.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    TEST(UrlTextTest, KeepsTheUnreservedCharactersOnly) {
        EXPECT_EQ(PercentEncode("Az09-._~"), "Az09-._~");
        EXPECT_EQ(PercentEncode("a b?c#d%e/f:g"), "a%20b%3Fc%23d%25e%2Ff%3Ag");
        EXPECT_TRUE(PercentEncode("").empty());
    }

    TEST(UrlTextTest, KeepsWhatTheCallerNames) {
        EXPECT_EQ(PercentEncode("/a b/c", "/"), "/a%20b/c");
        EXPECT_EQ(PercentEncode("C:/a?", "/:"), "C:/a%3F");
    }

    TEST(UrlTextTest, EncodesEveryByteOfACharacter) {
        EXPECT_EQ(PercentEncode("Ё"), "%D0%81");
        EXPECT_EQ(PercentEncode(StringView("\0", 1)), "%00");
    }

}  // namespace BECore::Tests
