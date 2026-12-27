#include "UrlText.h"

#include <BECore/Utils/AsciiText.h>

namespace BECore {

    namespace {

        constexpr StringView kDigits = "0123456789ABCDEF";
        constexpr StringView kUnreservedMarks = "-._~";
        constexpr uint32_t kDigitBits = 4;
        constexpr uint32_t kDigitMask = 0xF;

    }  // namespace

    String PercentEncode(StringView text, StringView keep) {
        String encoded;
        encoded.reserve(text.size());
        for (const char symbol : text) {
            if (AsciiText::IsAlpha(symbol) || AsciiText::IsDigit(symbol) || kUnreservedMarks.find(symbol) != StringView::npos || keep.find(symbol) != StringView::npos) {
                encoded.push_back(symbol);
                continue;
            }
            const auto byte = static_cast<uint8_t>(symbol);
            encoded.push_back('%');
            encoded.push_back(kDigits[byte >> kDigitBits]);
            encoded.push_back(kDigits[byte & kDigitMask]);
        }
        return encoded;
    }

}  // namespace BECore
