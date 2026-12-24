#include "UITidyMessage.h"

#include <BECore/Text/Utf8.h>

namespace BECore::UIText {

    namespace {

        constexpr StringView kCutMark = "...";
        constexpr uint8_t kFirstPrintable = 0x20;
        constexpr uint8_t kDeleteCharacter = 0x7F;

        String Tidy(StringView text, size_t maxBytes) {
            const StringView kept = text.size() > maxBytes ? Utf8::CutToBytes(text, maxBytes - kCutMark.size()) : text;
            String result(kept.data(), kept.size());
            for (char& c : result) {
                const auto byte = static_cast<uint8_t>(c);
                if (byte < kFirstPrintable || byte == kDeleteCharacter) {
                    c = ' ';
                }
            }
            if (kept.size() < text.size()) {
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
