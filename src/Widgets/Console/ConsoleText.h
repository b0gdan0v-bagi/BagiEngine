#pragma once

#include <BECore/Types/Types.h>

namespace BECore {

    /// What splits the words of the Console's command line and of the external editor's template: a space or a tab
    [[nodiscard]] constexpr bool IsBlank(char c) {
        return c == ' ' || c == '\t';
    }

    /// @p text without the blanks at both ends; the view points into @p text
    [[nodiscard]] constexpr StringView TrimBlanks(StringView text) {
        while (!text.empty() && IsBlank(text.front())) {
            text.remove_prefix(1);
        }
        while (!text.empty() && IsBlank(text.back())) {
            text.remove_suffix(1);
        }
        return text;
    }

}  // namespace BECore
