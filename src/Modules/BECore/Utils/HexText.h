#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <cstddef>
#include <cstdint>

/// Lower-case hex text of ids, tokens and keys
namespace BECore {

    /// Appends the 8 digits of @p word, the leading zeros included
    void AppendHexWord(String& out, uint32_t word);

    /// 8 digits for each of @p words words from the system's generator: an id or a token that differs between runs
    [[nodiscard]] String RandomHex(size_t words);

    /// `RandomHex` with the words of @p source
    [[nodiscard]] String RandomHex(size_t words, FunctionRef<uint32_t()> source);

    /// True when @p text is exactly @p length digits `0`..`9` and `a`..`f`; upper case is refused
    [[nodiscard]] bool IsLowerHex(StringView text, size_t length);

}  // namespace BECore
