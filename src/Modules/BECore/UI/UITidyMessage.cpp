#include "UITidyMessage.h"

namespace BECore::UIText {

    namespace {

        constexpr StringView kCutMark = "...";
        constexpr uint8_t kContinuationMask = 0xC0;
        constexpr uint8_t kContinuationBits = 0x80;
        constexpr uint8_t kFirstPrintable = 0x20;
        constexpr uint8_t kDeleteCharacter = 0x7F;

        String Tidy(StringView text, size_t maxBytes) {
            size_t length = text.size();
            if (length > maxBytes) {
                length = maxBytes - kCutMark.size();
                // text[length] is the first byte left out: when it continues a character, that character goes too
                while (length > 0 && (static_cast<uint8_t>(text[length]) & kContinuationMask) == kContinuationBits) {
                    --length;
                }
            }
            String result(text.data(), length);
            for (char& c : result) {
                const auto byte = static_cast<uint8_t>(c);
                if (byte < kFirstPrintable || byte == kDeleteCharacter) {
                    c = ' ';
                }
            }
            if (length < text.size()) {
                result.append(kCutMark.data(), kCutMark.size());
            }
            return result;
        }

    }  // namespace

    String TidyMessage(StringView text) {
        return Tidy(text, kMaxMessageBytes);
    }

    String Excerpt(StringView text) {
        return Tidy(text, kMaxExcerptBytes);
    }

}  // namespace BECore::UIText
