#pragma once

#include <BECore/Utils/AsciiText.h>

namespace BECore {

    [[deprecated("use AsciiText::IsIdentifierStart")]] [[nodiscard]] constexpr bool IsScriptIdentifierStart(char c) {
        return AsciiText::IsIdentifierStart(c);
    }

    [[deprecated("use AsciiText::IsIdentifierPart")]] [[nodiscard]] constexpr bool IsScriptIdentifierPart(char c) {
        return AsciiText::IsIdentifierPart(c);
    }

    [[deprecated("use AsciiText::IsIdentifier")]] [[nodiscard]] constexpr bool IsScriptIdentifier(StringView text) {
        return AsciiText::IsIdentifier(text);
    }

}  // namespace BECore
