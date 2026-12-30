#pragma once

// Edits of a text for tests and fuzz targets: no gtest, a caller says in its own way that the text was not there.

#include <BECore/Types/Types.h>
#include <cstddef>

namespace BECore::Tests {

    /// Replaces the first @p from of @p text at or after @p start with @p to; false, and the text as it was, when there is none
    [[nodiscard]] inline bool ReplaceFirst(String& text, StringView from, StringView to, size_t start = 0) {
        const size_t at = text.find(from.data(), start, from.size());
        if (at == String::npos) {
            return false;
        }
        text.replace(at, from.size(), to.data(), to.size());
        return true;
    }

}  // namespace BECore::Tests
