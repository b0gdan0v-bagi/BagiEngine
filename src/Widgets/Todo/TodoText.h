#pragma once

#include <BECore/Types/Types.h>

namespace BECore {

    /// The longest prefix of @p text within @p limit bytes that does not end inside a UTF-8 sequence
    [[nodiscard]] inline StringView CutTodoText(StringView text, size_t limit) {
        if (text.size() <= limit) {
            return text;
        }
        constexpr unsigned char kContinuationMask = 0xC0;
        constexpr unsigned char kContinuation = 0x80;
        size_t end = limit;
        while (end > 0 && (static_cast<unsigned char>(text[end]) & kContinuationMask) == kContinuation) {
            --end;
        }
        return text.substr(0, end);
    }

    /// @p text without a leading UTF-8 byte order mark: a JsonTape refuses the mark, and Notepad writes one into a file the person edited
    [[nodiscard]] inline StringView WithoutTodoBom(StringView text) {
        constexpr StringView kUtf8Bom = "\xEF\xBB\xBF";
        if (text.starts_with(kUtf8Bom)) {
            text.remove_prefix(kUtf8Bom.size());
        }
        return text;
    }

}  // namespace BECore
