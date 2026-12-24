#pragma once

#include <BECore/Types/Types.h>

namespace BECore::Utf8 {

    /// What an invalid byte sequence decodes to
    constexpr char32_t kReplacement = 0xFFFD;

    /// The last code point of Unicode
    constexpr char32_t kMaxCodePoint = 0x10FFFF;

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

}  // namespace BECore::Utf8
