#include <Common/Printers.h>
#include <RemoteControl/HttpText.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    TEST(HttpTextTest, ATokenTakesTheSymbolsOfTcharAndNothingElse) {
        EXPECT_TRUE(IsHttpToken("!#$%&'*+-.^_`|~aZ09"));
        for (const StringView text : {"", "a b", "a:b", "a(b", "a\"b", "a/b", "a@b", "a\x80"}) {
            EXPECT_FALSE(IsHttpToken(text)) << String(text.data(), text.size()).c_str();
        }
    }

    TEST(HttpTextTest, AValueTakesTabsAndHighBytesWhereAVisibleTextDoesNot) {
        for (const StringView text : {"a\tb", "a b", "caf\xC3\xA9"}) {
            EXPECT_TRUE(IsHttpValue(text));
            EXPECT_FALSE(IsHttpVisible(text));
        }
        EXPECT_TRUE(IsHttpValue(""));
        EXPECT_FALSE(IsHttpVisible(""));
        for (const StringView text : {"a\x7F", "a\x1F", "a\r", "a\n"}) {
            EXPECT_FALSE(IsHttpValue(text));
            EXPECT_FALSE(IsHttpVisible(text));
        }
    }

    TEST(HttpTextTest, ALengthHasNoSignAndNoBlank) {
        for (const StringView text : {"", "+1", "-1", " 1", "1 ", "0x1"}) {
            EXPECT_FALSE(ParseContentLength(text).has_value()) << String(text.data(), text.size()).c_str();
        }
    }

    TEST(HttpTextTest, ALineEndsAsTheCallerSays) {
        StringView rest = "A: 1\nB: 2\r\n";
        const auto strict = ReadHttpHeaderLine(rest, HttpLineEnd::CrLf);
        ASSERT_FALSE(strict.has_value());
        EXPECT_EQ(strict.error(), HttpLineFault::ControlCharacter);
        EXPECT_TRUE(rest.empty());

        rest = "A: 1\nB: 2";
        const auto first = ReadHttpHeaderLine(rest, HttpLineEnd::CrLfOrLf);
        ASSERT_TRUE(first.has_value());
        EXPECT_TRUE(first->value == "1");
        const auto last = ReadHttpHeaderLine(rest, HttpLineEnd::CrLfOrLf);
        ASSERT_TRUE(last.has_value());
        EXPECT_TRUE(last->name == "B") << "a text with no line end is one line";
        EXPECT_TRUE(rest.empty());
    }

}  // namespace BECore::Tests
