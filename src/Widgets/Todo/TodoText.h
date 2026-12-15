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

    /// @p symbol in lower case when it is an ASCII capital; the locale never matters to an id, a tag or a host
    [[nodiscard]] inline char LowerTodoAscii(char symbol) {
        return symbol >= 'A' && symbol <= 'Z' ? static_cast<char>(symbol - 'A' + 'a') : symbol;
    }

    [[nodiscard]] inline String UpperTodoAscii(StringView text) {
        String upper(text);
        for (char& symbol : upper) {
            if (symbol >= 'a' && symbol <= 'z') {
                symbol = static_cast<char>(symbol - 'a' + 'A');
            }
        }
        return upper;
    }

    /// @p text without the blanks (space, tab, line breaks) at either end
    [[nodiscard]] inline StringView TrimTodoText(StringView text) {
        const auto isBlank = [](char symbol) { return symbol == ' ' || symbol == '\t' || symbol == '\r' || symbol == '\n'; };
        while (!text.empty() && isBlank(text.front())) {
            text.remove_prefix(1);
        }
        while (!text.empty() && isBlank(text.back())) {
            text.remove_suffix(1);
        }
        return text;
    }

    [[nodiscard]] inline bool ContainsTodoString(const Vector<String>& list, StringView text) {
        for (const String& item : list) {
            if (item == text) {
                return true;
            }
        }
        return false;
    }

}  // namespace BECore
