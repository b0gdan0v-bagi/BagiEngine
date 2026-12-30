#include <BECore/Text/Utf8.h>
#include <Common/Printers.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        Vector<char32_t> DecodeAll(StringView text) {
            Vector<char32_t> result;
            size_t pos = 0;
            while (pos < text.size()) {
                result.push_back(Utf8::DecodeNext(text, pos));
            }
            return result;
        }

    }  // namespace

    TEST(Utf8Test, DecodesAscii) {
        const auto result = DecodeAll("Aa 1");

        ASSERT_EQ(result.size(), 4u);
        EXPECT_EQ(result[0], U'A');
        EXPECT_EQ(result[3], U'1');
    }

    TEST(Utf8Test, DecodesCyrillicAndOtherMultiByteSequences) {
        const auto result = DecodeAll("Жяé…\U0001F600");

        ASSERT_EQ(result.size(), 5u);
        EXPECT_EQ(result[0], 0x0416u);   // Ж, two bytes
        EXPECT_EQ(result[1], 0x044Fu);   // я
        EXPECT_EQ(result[2], 0x00E9u);   // é
        EXPECT_EQ(result[3], 0x2026u);   // …, three bytes
        EXPECT_EQ(result[4], 0x1F600u);  // four bytes
    }

    TEST(Utf8Test, DecodeAdvancesPastTheSequence) {
        const StringView text = "Ж!";
        size_t pos = 0;

        EXPECT_EQ(Utf8::DecodeNext(text, pos), 0x0416u);
        EXPECT_EQ(pos, 2u);
        EXPECT_EQ(Utf8::DecodeNext(text, pos), U'!');
        EXPECT_EQ(pos, 3u);
    }

    TEST(Utf8Test, DecodeAtTheEndAnswersZeroAndStays) {
        size_t pos = 3;

        EXPECT_EQ(Utf8::DecodeNext("abc", pos), 0u);
        EXPECT_EQ(pos, 3u);
    }

    TEST(Utf8Test, MalformedBytesGiveTheReplacementOneByteAtATime) {
        // A stray continuation byte, a truncated two-byte sequence, an overlong 'A', a surrogate, past U+10FFFF
        const StringView stray("\x80", 1);
        const StringView truncated("\xD0", 1);
        const StringView overlong("\xC1\x81", 2);
        const StringView surrogate("\xED\xA0\x80", 3);
        const StringView tooBig("\xF4\x90\x80\x80", 4);

        for (const StringView text : {stray, truncated, overlong, surrogate, tooBig}) {
            size_t pos = 0;
            EXPECT_EQ(Utf8::DecodeNext(text, pos), Utf8::kReplacement);
            EXPECT_EQ(pos, 1u);
        }
    }

    TEST(Utf8Test, ADamagedSequenceDoesNotSwallowTheNextCharacter) {
        const StringView text("\xD0z", 2);  // a lead byte followed by an ASCII letter
        const auto result = DecodeAll(text);

        ASSERT_EQ(result.size(), 2u);
        EXPECT_EQ(result[0], Utf8::kReplacement);
        EXPECT_EQ(result[1], U'z');
    }

    TEST(Utf8Test, AppendRoundTripsEveryLength) {
        String encoded;
        for (const char32_t codePoint : {U'A', char32_t{0x00E9}, char32_t{0x0416}, char32_t{0x2026}, char32_t{0x1F600}}) {
            Utf8::Append(encoded, codePoint);
        }

        const auto decoded = DecodeAll(encoded);
        ASSERT_EQ(decoded.size(), 5u);
        EXPECT_EQ(decoded[0], U'A');
        EXPECT_EQ(decoded[4], 0x1F600u);
        EXPECT_EQ(encoded.size(), 1u + 2u + 2u + 3u + 4u);
    }

    TEST(Utf8Test, AppendWritesTheReplacementForANonScalarValue) {
        String encoded;
        Utf8::Append(encoded, 0xD800);
        Utf8::Append(encoded, 0x110000);

        const auto decoded = DecodeAll(encoded);
        ASSERT_EQ(decoded.size(), 2u);
        EXPECT_EQ(decoded[0], Utf8::kReplacement);
        EXPECT_EQ(decoded[1], Utf8::kReplacement);
    }

    TEST(Utf8Test, CountsCodePointsNotBytes) {
        EXPECT_EQ(Utf8::CountCodePoints("Привет"), 6u);
        EXPECT_EQ(Utf8::CountCodePoints(""), 0u);
        EXPECT_EQ(Utf8::CountCodePoints(StringView("a\x80z", 3)), 3u);
    }

    TEST(Utf8Test, CutToBytesNeverEndsInsideACharacter) {
        const StringView text = "a€z";  // one byte, three bytes, one byte

        EXPECT_EQ(Utf8::CutToBytes(text, 0), "");
        EXPECT_EQ(Utf8::CutToBytes(text, 1), "a");
        EXPECT_EQ(Utf8::CutToBytes(text, 2), "a");
        EXPECT_EQ(Utf8::CutToBytes(text, 3), "a");
        EXPECT_EQ(Utf8::CutToBytes(text, 4), "a€");
        EXPECT_EQ(Utf8::CutToBytes(text, text.size()), text);
        EXPECT_EQ(Utf8::CutToBytes(text, text.size() + 1), text);
    }

    TEST(Utf8Test, TakesOneByteOrderMarkAtTheStartOnly) {
        EXPECT_EQ(Utf8::WithoutByteOrderMark("\xEF\xBB\xBF<a/>"), "<a/>");
        EXPECT_EQ(Utf8::WithoutByteOrderMark("\xEF\xBB\xBF\xEF\xBB\xBF"), "\xEF\xBB\xBF");
        EXPECT_EQ(Utf8::WithoutByteOrderMark("a\xEF\xBB\xBF"), "a\xEF\xBB\xBF");
        EXPECT_EQ(Utf8::WithoutByteOrderMark("\xEF\xBB"), "\xEF\xBB");
        EXPECT_TRUE(Utf8::WithoutByteOrderMark("").empty());
    }

    TEST(Utf8Test, EncodeWritesWhatAppendAppends) {
        // One code point of each length, then two that are no scalar values
        for (const char32_t codePoint : {U'A', U'\u0416', U'\u2026', U'\U0001F600', static_cast<char32_t>(0xD800), static_cast<char32_t>(0x110000)}) {
            char bytes[4] = {};
            const size_t count = Utf8::Encode(bytes, codePoint);
            String appended;
            Utf8::Append(appended, codePoint);
            EXPECT_EQ(StringView(bytes, count), StringView(appended)) << static_cast<uint32_t>(codePoint);
        }
    }

    TEST(Utf8Test, FindsControlCharactersAndNoLettersForThem) {
        EXPECT_TRUE(Utf8::HasControlCharacter("a\nb"));
        EXPECT_TRUE(Utf8::HasControlCharacter(StringView("a\0b", 3)));
        EXPECT_TRUE(Utf8::HasControlCharacter("\x7F"));
        EXPECT_TRUE(Utf8::HasControlCharacter("a\xC2\x85"));  // U+0085, a C1 control
        // Cyrillic holds continuation bytes of the C1 range, and U+00A0 shares the lead byte of C1
        EXPECT_FALSE(Utf8::HasControlCharacter("Привет, Ёж \xC2\xA0"));
        EXPECT_FALSE(Utf8::HasControlCharacter("\xC2"
                                               "A"));  // a lead byte of C1 with no continuation
        EXPECT_FALSE(Utf8::HasControlCharacter(""));
    }

    TEST(Utf8Test, QuotableTextMasksOneCharacterPerControl) {
        EXPECT_EQ(Utf8::QuotableText("a\r\nb\x7F", 64), "a??b?");
        EXPECT_EQ(Utf8::QuotableText("a\xC2\x9B"
                                     "b",
                                     64),
                  "a?b");
        EXPECT_EQ(Utf8::QuotableText("Ёж \xC2\xA0", 64), "Ёж \xC2\xA0");
    }

    TEST(Utf8Test, QuotableTextCutsBetweenCharacters) {
        // Every letter takes two bytes, so a limit of five falls inside the third
        EXPECT_EQ(Utf8::QuotableText("Привет", 5), "Пр...");
        EXPECT_EQ(Utf8::QuotableText("Привет", 12), "Привет");
        EXPECT_EQ(Utf8::QuotableText("abc", 3), "abc");
        EXPECT_EQ(Utf8::QuotableText("abcd", 3), "abc...");
    }

    TEST(Utf8Test, OneLineTextMakesABlankOfEveryCharacterThatBreaksALine) {
        EXPECT_EQ(Utf8::OneLineText(StringView("a\0b\tc\r\nd", 8)), "a b c  d");
        // DEL, the first and the last C1, the line and the paragraph separator
        EXPECT_EQ(Utf8::OneLineText("a\x7F"
                                    "b\xC2\x80"
                                    "c\xC2\x9F"
                                    "d\xE2\x80\xA8"
                                    "e\xE2\x80\xA9"
                                    "f"),
                  "a b c d e f");
        EXPECT_EQ(Utf8::OneLineText("\xC2\xA0\xC3\xA9"), "\xC2\xA0\xC3\xA9");
        EXPECT_EQ(Utf8::OneLineText(" padded\n"), " padded ");
    }

    TEST(Utf8Test, OneLineTextReplacesAMalformedByte) {
        EXPECT_EQ(Utf8::OneLineText("a\xFF"
                                    "b"),
                  "a\xEF\xBF\xBD"
                  "b");
    }

    TEST(Utf8Test, OneLineTextIsCutBetweenCharacters) {
        EXPECT_EQ(Utf8::OneLineText("ab\xC3\xA9"
                                    "c",
                                    3),
                  "ab");
        EXPECT_EQ(Utf8::OneLineText("ab\xC3\xA9"
                                    "c",
                                    4),
                  "ab\xC3\xA9");
        // The replacement is longer than the byte it stands for, and the limit holds on the result
        EXPECT_EQ(Utf8::OneLineText("ab\xFF", 4), "ab");
    }

    TEST(Utf8Test, AppendOneLineKeepsWhatTheTextAlreadyHolds) {
        String out = "keep\n";
        Utf8::AppendOneLine(out, "one\ntwo", 5);
        EXPECT_EQ(out, "keep\none t");
    }

}  // namespace BECore::Tests
