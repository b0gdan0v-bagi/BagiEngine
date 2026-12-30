#pragma once

#include <BECore/Types/Types.h>

namespace BECore::Utf8 {

    /// What an invalid byte sequence decodes to
    constexpr char32_t kReplacement = 0xFFFD;

    /// The last code point of Unicode
    constexpr char32_t kMaxCodePoint = 0x10FFFF;

    /// True for a byte that continues a UTF-8 sequence, so no character starts at it
    [[nodiscard]] bool IsContinuation(uint8_t byte);

    /// Whether a line cannot hold @p codePoint as it is: a C0 control, DEL, a C1 control, U+2028 or U+2029
    [[nodiscard]] bool BreaksLine(char32_t codePoint);

    /// Decodes the code point that starts at @p pos and moves @p pos past it. A malformed sequence (a stray continuation
    /// byte, a truncated or overlong sequence, a surrogate, a value past U+10FFFF) gives kReplacement and consumes one byte,
    /// so a loop over any bytes always ends. Returns 0 and leaves @p pos alone when @p pos is at or past the end.
    [[nodiscard]] char32_t DecodeNext(StringView text, size_t& pos);

    /// Appends @p codePoint as UTF-8; a value that is not a Unicode scalar value appends kReplacement
    void Append(String& out, char32_t codePoint);

    /// The number of code points in @p text (malformed bytes count one each, like DecodeNext)
    [[nodiscard]] size_t CountCodePoints(StringView text);

    /// The longest start of @p text of at most @p maxBytes that does not end inside a UTF-8 sequence; a view of @p text
    [[nodiscard]] StringView CutToBytes(StringView text, size_t maxBytes);

    /// Copies @p text into the non-empty @p buffer, cut as CutToBytes cuts it to fit with its terminator; false and nothing
    /// written when the buffer already holds @p text
    bool CopyToBuffer(Span<char> buffer, StringView text);

    /// @p text without the byte order mark at its start, a view of @p text. One mark only: a second one is text
    [[nodiscard]] StringView WithoutByteOrderMark(StringView text);

    /// Writes @p codePoint into @p out as `Append` does and returns the number of bytes written; no terminating zero
    [[nodiscard]] size_t Encode(char (&out)[4], char32_t codePoint);

    /// True when @p text holds a C0 control, DEL or a C1 control (a two-byte sequence)
    [[nodiscard]] bool HasControlCharacter(StringView text);

    /// A client's text made fit to quote in a message, a log line or a reply: cut to @p maxBytes between characters, each control
    /// character replaced with one `?`, `...` appended when something was cut (so the result may be longer than @p maxBytes)
    [[nodiscard]] String QuotableText(StringView text, size_t maxBytes);

    /// Appends another program's text to @p out as one line: each C0, DEL, C1, U+2028 and U+2029 becomes one blank, a malformed byte
    /// kReplacement. At most @p maxBytes are appended, cut between characters. Nothing is trimmed, and @p text must not view @p out
    void AppendOneLine(String& out, StringView text, size_t maxBytes = String::npos);

    /// AppendOneLine() into a string of its own
    [[nodiscard]] String OneLineText(StringView text, size_t maxBytes = String::npos);

}  // namespace BECore::Utf8
