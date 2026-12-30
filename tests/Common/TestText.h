#pragma once

#include <BECore/Types/Types.h>
#include <Common/TextEdit.h>
#include <cstddef>
#include <gtest/gtest.h>

namespace BECore::Tests {

    inline bool Contains(StringView text, StringView part) {
        return text.find(part) != StringView::npos;
    }

    /// @p text with its first @p from replaced by @p to. A missing @p from fails the test and leaves the text as it was: a copy that changed nothing would prove nothing
    [[nodiscard]] inline String Replaced(StringView text, StringView from, StringView to) {
        String result(text.data(), text.size());
        if (!ReplaceFirst(result, from, to)) {
            ADD_FAILURE() << "no '" << String(from.data(), from.size()).c_str() << "' in " << result.c_str();
        }
        return result;
    }

    /// @p text with every @p from replaced by @p to, unchanged when there is none
    [[nodiscard]] inline String ReplacedAll(StringView text, StringView from, StringView to) {
        String result(text.data(), text.size());
        for (size_t at = result.find(from.data(), 0, from.size()); at != String::npos; at = result.find(from.data(), at + to.size(), from.size())) {
            result.replace(at, from.size(), to.data(), to.size());
        }
        return result;
    }

    /// The number of characters (code points) of a UTF-8 text: the length of a word, whatever the language
    [[nodiscard]] inline size_t Characters(StringView text) {
        size_t count = 0;
        for (const char c : text) {
            if ((static_cast<unsigned char>(c) & 0xC0u) != 0x80u) {
                ++count;
            }
        }
        return count;
    }

}  // namespace BECore::Tests
