#include <BECore/Utils/AsciiText.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    using namespace AsciiText;

    TEST(AsciiTextTest, ToLowerChangesOnlyAsciiCapitals) {
        EXPECT_EQ(ToLower('A'), 'a');
        EXPECT_EQ(ToLower('Z'), 'z');
        EXPECT_EQ(ToLower('a'), 'a');
        for (int byte = 0; byte < 256; ++byte) {
            const char letter = static_cast<char>(byte);
            const bool capital = byte >= 'A' && byte <= 'Z';
            EXPECT_EQ(ToLower(letter), capital ? static_cast<char>(byte + 'a' - 'A') : letter) << byte;
        }
        // The first byte of U+00C3 is negative where `char` is signed and must stay as it is
        EXPECT_EQ(ToLower(static_cast<char>(0xC3)), static_cast<char>(0xC3));
    }

    TEST(AsciiTextTest, ToLowerStringLowersEveryLetter) {
        EXPECT_EQ(ToLowerString("Sec-WebSocket-Key: B"), "sec-websocket-key: b");
        EXPECT_TRUE(ToLowerString("").empty());
    }

    TEST(AsciiTextTest, EqualsIgnoreCaseComparesWholeTexts) {
        EXPECT_TRUE(EqualsIgnoreCase("WebSocket", "websocket"));
        EXPECT_TRUE(EqualsIgnoreCase("", ""));
        EXPECT_FALSE(EqualsIgnoreCase("websockets", "websocket"));
        EXPECT_FALSE(EqualsIgnoreCase("websocke!", "websocket"));
    }

    TEST(AsciiTextTest, StartsWithIgnoreCase) {
        EXPECT_TRUE(StartsWithIgnoreCase("ws://host", "ws://"));
        EXPECT_TRUE(StartsWithIgnoreCase("WS://host", "ws://"));
        EXPECT_TRUE(StartsWithIgnoreCase("ws://", "ws://"));
        EXPECT_TRUE(StartsWithIgnoreCase("anything", ""));
        EXPECT_TRUE(StartsWithIgnoreCase("", ""));
        EXPECT_FALSE(StartsWithIgnoreCase("ws:/", "ws://"));
        EXPECT_FALSE(StartsWithIgnoreCase("wss://host", "ws://"));
    }

    TEST(AsciiTextTest, EndsWithIgnoreCase) {
        EXPECT_TRUE(EndsWithIgnoreCase("Panel.UI.XML", ".ui.xml"));
        EXPECT_TRUE(EndsWithIgnoreCase("a", ""));
        EXPECT_FALSE(EndsWithIgnoreCase("xml", ".xml"));
        EXPECT_FALSE(EndsWithIgnoreCase("a.xml.bak", ".xml"));
    }

    TEST(AsciiTextTest, BlanksAreSpaceAndTabAndWhitespaceAddsLineBreaks) {
        for (int byte = 0; byte < 256; ++byte) {
            const char letter = static_cast<char>(byte);
            const bool blank = byte == ' ' || byte == '\t';
            EXPECT_EQ(IsBlank(letter), blank) << byte;
            EXPECT_EQ(IsWhitespace(letter), blank || byte == '\r' || byte == '\n') << byte;
        }
    }

    TEST(AsciiTextTest, TrimEndKeepsTheStart) {
        constexpr StringView kText = "  a b \t\r\n";
        EXPECT_EQ(TrimEnd(kText, kWhitespace), "  a b");
        EXPECT_EQ(TrimEnd(kText, kWhitespace).data(), kText.data());
        EXPECT_TRUE(TrimEnd(" \t", kHeaderBlanks).empty());
        EXPECT_TRUE(TrimEnd("", kHeaderBlanks).empty());
    }

    TEST(AsciiTextTest, TrimBlanksKeepsInnerBlanksAndLineBreaks) {
        EXPECT_EQ(TrimBlanks("  \tvalue with  space \t "), "value with  space");
        EXPECT_EQ(TrimBlanks("\r\nvalue\r\n"), "\r\nvalue\r\n");
        EXPECT_TRUE(TrimBlanks("").empty());
        EXPECT_TRUE(TrimBlanks(" \t \t").empty());
    }

    TEST(AsciiTextTest, TrimWhitespaceTakesLineBreaksToo) {
        EXPECT_EQ(TrimWhitespace(" \r\n\ta b\t\r\n "), "a b");
        EXPECT_TRUE(TrimWhitespace("").empty());
        EXPECT_TRUE(TrimWhitespace(" \r\n\t").empty());
        EXPECT_EQ(Trim("xxaxx", "x"), "a");
    }

    TEST(AsciiTextTest, TrimOfAnAllBlankTextPointsAtItsEnd) {
        // The CSS parser subtracts data() of a trimmed part to report its line
        const StringView blank = " \t ";
        EXPECT_EQ(TrimBlanks(blank).data(), blank.data() + blank.size());
    }

    TEST(AsciiTextTest, ParsePortAcceptsOneToSixtyFiveThousandOnly) {
        EXPECT_EQ(ParsePort("1"), 1);
        EXPECT_EQ(ParsePort("8080"), 8080);
        EXPECT_EQ(ParsePort("65535"), 65535);
        EXPECT_EQ(ParsePort("00080"), 80);
        for (const StringView bad : {StringView(""), StringView("0"), StringView("65536"), StringView("99999"), StringView("123456"), StringView("+1"), StringView("-1"), StringView(" 80"),
                                     StringView("8o"), StringView("80 ")}) {
            EXPECT_FALSE(ParsePort(bad).has_value()) << bad.data();
            EXPECT_FALSE(IsPort(bad)) << bad.data();
        }
        EXPECT_TRUE(IsPort("443"));
    }

    TEST(AsciiTextTest, ContainsIgnoreCaseFindsAPartAnywhere) {
        EXPECT_TRUE(ContainsIgnoreCase("Scene Tree", "scene"));
        EXPECT_TRUE(ContainsIgnoreCase("Scene Tree", "E tr"));
        EXPECT_TRUE(ContainsIgnoreCase("Scene Tree", "TREE"));
        EXPECT_TRUE(ContainsIgnoreCase("Scene Tree", ""));
        EXPECT_TRUE(ContainsIgnoreCase("", ""));
        EXPECT_FALSE(ContainsIgnoreCase("Scene", "Scenes"));
        EXPECT_FALSE(ContainsIgnoreCase("Scene Tree", "seen"));
    }

    TEST(AsciiTextTest, HexAndHostCharactersOverEveryByte) {
        for (int byte = 0; byte < 256; ++byte) {
            const char letter = static_cast<char>(byte);
            const bool digit = byte >= '0' && byte <= '9';
            const bool hexLetter = (byte >= 'a' && byte <= 'f') || (byte >= 'A' && byte <= 'F');
            const bool letterOfName = (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z');
            EXPECT_EQ(IsDigit(letter), digit) << byte;
            EXPECT_EQ(IsHexDigit(letter), digit || hexLetter) << byte;
            EXPECT_EQ(IsAlpha(letter), letterOfName) << byte;
            EXPECT_EQ(IsHostCharacter(letter), digit || letterOfName || byte == '-' || byte == '.') << byte;
        }
    }

    TEST(AsciiTextTest, ControlAndNameCharactersOverEveryByte) {
        for (int byte = 0; byte < 256; ++byte) {
            const char letter = static_cast<char>(byte);
            const bool word = (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') || byte == '_';
            const bool digit = byte >= '0' && byte <= '9';
            EXPECT_EQ(IsControl(letter), byte < ' ' || byte == 127) << byte;
            EXPECT_EQ(IsIdentifierStart(letter), word) << byte;
            EXPECT_EQ(IsIdentifierPart(letter), word || digit) << byte;
            EXPECT_EQ(IsNameCharacter(letter), word || digit || byte == '-') << byte;
        }
    }

    TEST(AsciiTextTest, IdentifierHasNoDigitFirstAndNoOtherCharacter) {
        static_assert(IsIdentifier("_a9"));
        static_assert(!IsIdentifier(""));
        static_assert(!IsIdentifier("9a"));
        static_assert(!IsIdentifier("a-b"));
        static_assert(!IsIdentifier("a b"));
        static_assert(IsControl('\n') && IsNameCharacter('-'));
        EXPECT_FALSE(IsIdentifier("имя"));
    }

}  // namespace BECore::Tests
