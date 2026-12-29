#pragma once

#include <BECore/Utils/AsciiText.h>
#include <cstdint>

namespace BECore {

    /// Printable ASCII but the space, what the names and paths handed to the web page may spell. Never a byte of a UTF-8 sequence
    [[nodiscard]] constexpr bool IsVisibleAscii(char letter) noexcept {
        const auto byte = static_cast<uint8_t>(letter);
        return byte > AsciiText::kFirstPrintable && byte < AsciiText::kDelete;
    }

}  // namespace BECore
