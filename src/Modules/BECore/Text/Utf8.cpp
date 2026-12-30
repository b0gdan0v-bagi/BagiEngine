#include "Utf8.h"

#include <BECore/Utils/AsciiText.h>

namespace BECore::Utf8 {

    namespace {

        constexpr uint8_t kContinuationMask = 0xC0;
        constexpr uint8_t kContinuationTag = 0x80;
        constexpr uint8_t kContinuationPayload = 0x3F;
        constexpr int kContinuationBits = 6;
        constexpr char32_t kSurrogateFirst = 0xD800;
        constexpr char32_t kSurrogateLast = 0xDFFF;
        /// Below it a lead byte is a character of its own, and a code point takes one byte
        constexpr uint8_t kSingleByteEnd = 0x80;
        constexpr StringView kByteOrderMark = "\xEF\xBB\xBF";
        /// A C1 control is this lead byte and a second byte up to kC1Last
        constexpr uint8_t kC1Lead = 0xC2;
        constexpr uint8_t kC1Last = 0x9F;
        constexpr char kMaskedControl = '?';
        constexpr StringView kCutMark = "...";
        constexpr char32_t kFirstPrintable = 0x20;
        constexpr char32_t kDelete = 0x7F;
        constexpr char32_t kLastC1CodePoint = 0x9F;
        constexpr char32_t kLineSeparator = 0x2028;
        constexpr char32_t kParagraphSeparator = 0x2029;

        /// A sequence of more than one byte: its lead byte has `tag` under `mask` and payload in the other bits
        struct SequenceForm {
            uint8_t mask = 0;
            uint8_t tag = 0;
            char32_t first = 0;  ///< the smallest code point of this length: below it a sequence is overlong
        };
        constexpr SequenceForm kTwoBytes{0xE0, 0xC0, 0x80};
        constexpr SequenceForm kThreeBytes{0xF0, 0xE0, 0x800};
        constexpr SequenceForm kFourBytes{0xF8, 0xF0, 0x10000};

        bool IsScalarValue(char32_t codePoint) {
            return codePoint <= kMaxCodePoint && !(codePoint >= kSurrogateFirst && codePoint <= kSurrogateLast);
        }

        /// Whether a line cannot hold @p codePoint as it is: a control or a separator that ends a line
        bool BreaksLine(char32_t codePoint) {
            return codePoint < kFirstPrintable || (codePoint >= kDelete && codePoint <= kLastC1CodePoint) || codePoint == kLineSeparator || codePoint == kParagraphSeparator;
        }

    }  // namespace

    bool IsContinuation(uint8_t byte) {
        return (byte & kContinuationMask) == kContinuationTag;
    }

    char32_t DecodeNext(StringView text, size_t& pos) {
        if (pos >= text.size()) {
            return 0;
        }
        const auto lead = static_cast<uint8_t>(text[pos]);
        size_t length = 0;
        char32_t codePoint = 0;
        char32_t smallest = 0;  // below this the sequence is overlong
        if (lead < kSingleByteEnd) {
            ++pos;
            return lead;
        } else if ((lead & kTwoBytes.mask) == kTwoBytes.tag) {
            length = 2;
            codePoint = lead & ~kTwoBytes.mask;
            smallest = kTwoBytes.first;
        } else if ((lead & kThreeBytes.mask) == kThreeBytes.tag) {
            length = 3;
            codePoint = lead & ~kThreeBytes.mask;
            smallest = kThreeBytes.first;
        } else if ((lead & kFourBytes.mask) == kFourBytes.tag) {
            length = 4;
            codePoint = lead & ~kFourBytes.mask;
            smallest = kFourBytes.first;
        } else {
            ++pos;  // a stray continuation byte or an impossible lead byte
            return kReplacement;
        }

        if (pos + length > text.size()) {
            ++pos;
            return kReplacement;
        }
        for (size_t i = 1; i < length; ++i) {
            const auto next = static_cast<uint8_t>(text[pos + i]);
            if (!IsContinuation(next)) {
                ++pos;
                return kReplacement;
            }
            codePoint = (codePoint << kContinuationBits) | (next & kContinuationPayload);
        }
        if (codePoint < smallest || !IsScalarValue(codePoint)) {
            ++pos;
            return kReplacement;
        }
        pos += length;
        return codePoint;
    }

    void Append(String& out, char32_t codePoint) {
        if (!IsScalarValue(codePoint)) {
            codePoint = kReplacement;
        }
        const auto push = [&out](uint32_t value) { out.push_back(static_cast<char>(value)); };
        if (codePoint < kSingleByteEnd) {
            push(codePoint);
        } else if (codePoint < kThreeBytes.first) {
            push(kTwoBytes.tag | (codePoint >> kContinuationBits));
            push(kContinuationTag | (codePoint & kContinuationPayload));
        } else if (codePoint < kFourBytes.first) {
            push(kThreeBytes.tag | (codePoint >> (2 * kContinuationBits)));
            push(kContinuationTag | ((codePoint >> kContinuationBits) & kContinuationPayload));
            push(kContinuationTag | (codePoint & kContinuationPayload));
        } else {
            push(kFourBytes.tag | (codePoint >> (3 * kContinuationBits)));
            push(kContinuationTag | ((codePoint >> (2 * kContinuationBits)) & kContinuationPayload));
            push(kContinuationTag | ((codePoint >> kContinuationBits) & kContinuationPayload));
            push(kContinuationTag | (codePoint & kContinuationPayload));
        }
    }

    StringView CutToBytes(StringView text, size_t maxBytes) {
        if (text.size() <= maxBytes) {
            return text;
        }
        // text[length] is the first byte left out: while it continues a character, the cut goes back
        size_t length = maxBytes;
        while (length > 0 && IsContinuation(static_cast<uint8_t>(text[length]))) {
            --length;
        }
        return text.substr(0, length);
    }

    bool CopyToBuffer(Span<char> buffer, StringView text) {
        if (text == StringView(buffer.data())) {
            return false;
        }
        const StringView cut = CutToBytes(text, buffer.size() - 1);
        std::copy(cut.begin(), cut.end(), buffer.data());
        buffer[cut.size()] = '\0';
        return true;
    }

    StringView WithoutByteOrderMark(StringView text) {
        return text.starts_with(kByteOrderMark) ? text.substr(kByteOrderMark.size()) : text;
    }

    size_t Encode(char (&out)[4], char32_t codePoint) {
        String encoded;  // short enough for its inline buffer, so nothing is allocated
        Append(encoded, codePoint);
        std::copy(encoded.begin(), encoded.end(), out);
        return encoded.size();
    }

    bool HasControlCharacter(StringView text) {
        uint8_t previous = 0;
        for (const char symbol : text) {
            const auto byte = static_cast<uint8_t>(symbol);
            if (AsciiText::IsControl(symbol) || (previous == kC1Lead && IsContinuation(byte) && byte <= kC1Last)) {
                return true;
            }
            previous = byte;
        }
        return false;
    }

    String QuotableText(StringView text, size_t maxBytes) {
        const StringView shown = CutToBytes(text, maxBytes);
        String quotable;
        quotable.reserve(shown.size() + kCutMark.size());
        for (size_t i = 0; i < shown.size(); ++i) {
            const auto byte = static_cast<uint8_t>(shown[i]);
            const auto next = static_cast<uint8_t>(i + 1 < shown.size() ? shown[i + 1] : 0);
            if (byte == kC1Lead && IsContinuation(next) && next <= kC1Last) {
                quotable.push_back(kMaskedControl);
                ++i;
                continue;
            }
            quotable.push_back(AsciiText::IsControl(shown[i]) ? kMaskedControl : shown[i]);
        }
        if (shown.size() < text.size()) {
            quotable.append(kCutMark.data(), kCutMark.size());
        }
        return quotable;
    }

    void AppendOneLine(String& out, StringView text, size_t maxBytes) {
        size_t room = maxBytes;
        for (size_t pos = 0; pos < text.size();) {
            const char32_t codePoint = DecodeNext(text, pos);
            char encoded[4];
            const size_t size = Encode(encoded, BreaksLine(codePoint) ? U' ' : codePoint);
            if (size > room) {
                break;
            }
            out.append(encoded, encoded + size);
            room -= size;
        }
    }

    String OneLineText(StringView text, size_t maxBytes) {
        String line;
        line.reserve(std::min(text.size(), maxBytes));
        AppendOneLine(line, text, maxBytes);
        return line;
    }

    size_t CountCodePoints(StringView text) {
        size_t count = 0;
        size_t pos = 0;
        while (pos < text.size()) {
            [[maybe_unused]] const char32_t skipped = DecodeNext(text, pos);
            ++count;
        }
        return count;
    }

}  // namespace BECore::Utf8
