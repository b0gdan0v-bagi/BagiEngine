#include "HttpText.h"

#include <BECore/Utils/AsciiText.h>

namespace BECore {

    namespace {

        constexpr StringView kCrLf = "\r\n";
        constexpr StringView kLf = "\n";

        /// What a token may hold besides letters and digits
        constexpr StringView kTokenSymbols = "!#$%&'*+-.^_`|~";

        bool IsValueCharacter(char letter) {
            const auto byte = static_cast<uint8_t>(letter);
            return letter == '\t' || (byte >= AsciiText::kFirstPrintable && byte != AsciiText::kDelete);
        }

    }  // namespace

    bool IsHttpToken(StringView text) {
        return !text.empty() &&
               std::all_of(text.begin(), text.end(), [](char letter) { return AsciiText::IsAlpha(letter) || AsciiText::IsDigit(letter) || kTokenSymbols.find(letter) != StringView::npos; });
    }

    bool IsHttpVisible(StringView text) {
        return !text.empty() && std::all_of(text.begin(), text.end(), [](char letter) { return letter >= '!' && letter <= '~'; });
    }

    bool IsHttpValue(StringView text) {
        return std::all_of(text.begin(), text.end(), IsValueCharacter);
    }

    Optional<size_t> ParseContentLength(StringView text) {
        if (text.empty() || !std::all_of(text.begin(), text.end(), AsciiText::IsDigit)) {
            return std::nullopt;
        }
        // Only digits are left, so a failure is a number that does not fit
        return StringUtils::ParseNumber<size_t>(text).value_or(std::numeric_limits<size_t>::max());
    }

    StringView TakeHttpLine(StringView& rest, HttpLineEnd lineEnd) {
        const bool bareLf = lineEnd == HttpLineEnd::CrLfOrLf;
        const StringView separator = bareLf ? kLf : kCrLf;
        const size_t end = rest.find(separator);
        StringView line = rest.substr(0, end);
        rest.remove_prefix(end == StringView::npos ? rest.size() : end + separator.size());
        if (bareLf && line.ends_with('\r')) {
            line.remove_suffix(1);
        }
        return line;
    }

    std::expected<HttpHeaderLine, HttpLineFault> ReadHttpHeaderLine(StringView& rest, HttpLineEnd lineEnd) {
        const StringView line = TakeHttpLine(rest, lineEnd);
        if (line.empty()) {
            return HttpHeaderLine{};
        }
        if (AsciiText::kHeaderBlanks.find(line.front()) != StringView::npos) {
            return std::unexpected(HttpLineFault::Folded);
        }
        const size_t colon = line.find(':');
        if (colon == StringView::npos || !IsHttpToken(line.substr(0, colon))) {
            return std::unexpected(HttpLineFault::NoName);
        }
        const StringView value = AsciiText::TrimBlanks(line.substr(colon + 1));
        if (!IsHttpValue(value)) {
            return std::unexpected(HttpLineFault::ControlCharacter);
        }
        return HttpHeaderLine{line.substr(0, colon), value};
    }

}  // namespace BECore
