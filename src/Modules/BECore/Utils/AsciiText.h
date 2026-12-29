#pragma once

#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>

/// Text rules of ASCII protocols (HTTP headers, URLs, command lines). Never the locale: a byte over 0x7F is not a letter, a digit or a blank,
/// whether `char` is signed or not. A `StringView` result borrows from the argument.
namespace BECore::AsciiText {

    inline constexpr size_t kMaxPortDigits = 5;
    inline constexpr uint32_t kMaxPort = 65535;
    inline constexpr StringView kHeaderBlanks = " \t";
    inline constexpr StringView kWhitespace = " \t\r\n";
    inline constexpr uint8_t kFirstPrintable = 0x20;
    inline constexpr uint8_t kDelete = 0x7F;

    /// @p letter with `A`..`Z` made lower case, anything else unchanged
    [[nodiscard]] constexpr char ToLower(char letter) noexcept {
        return (letter >= 'A' && letter <= 'Z') ? static_cast<char>(letter - 'A' + 'a') : letter;
    }

    [[nodiscard]] constexpr bool IsDigit(char letter) noexcept {
        return letter >= '0' && letter <= '9';
    }

    [[nodiscard]] constexpr bool IsAlpha(char letter) noexcept {
        const char lower = ToLower(letter);
        return lower >= 'a' && lower <= 'z';
    }

    [[nodiscard]] constexpr bool IsHexDigit(char letter) noexcept {
        const char lower = ToLower(letter);
        return IsDigit(letter) || (lower >= 'a' && lower <= 'f');
    }

    /// A letter, a digit, `-` or `.`: what the host of an Origin may spell (a URL's host adds `_` on its own)
    [[nodiscard]] constexpr bool IsHostCharacter(char letter) noexcept {
        return IsAlpha(letter) || IsDigit(letter) || letter == '-' || letter == '.';
    }

    /// A C0 control or DEL. A byte of a UTF-8 sequence is none: text that may hold C1 controls takes `Utf8::HasControlCharacter`
    [[nodiscard]] constexpr bool IsControl(char letter) noexcept {
        const auto byte = static_cast<uint8_t>(letter);
        return byte < kFirstPrintable || byte == kDelete;
    }

    /// A space or a tab: what splits the words of a command line
    [[nodiscard]] constexpr bool IsBlank(char letter) noexcept {
        return kHeaderBlanks.find(letter) != StringView::npos;
    }

    /// A blank or a line break
    [[nodiscard]] constexpr bool IsWhitespace(char letter) noexcept {
        return kWhitespace.find(letter) != StringView::npos;
    }

    /// A letter, a digit, `_` or `-`: what a file name or an id may spell
    [[nodiscard]] constexpr bool IsNameCharacter(char letter) noexcept {
        return IsAlpha(letter) || IsDigit(letter) || letter == '_' || letter == '-';
    }

    /// A letter or `_`: what a word of a script or a command name may start with
    [[nodiscard]] constexpr bool IsIdentifierStart(char letter) noexcept {
        return IsAlpha(letter) || letter == '_';
    }

    [[nodiscard]] constexpr bool IsIdentifierPart(char letter) noexcept {
        return IsIdentifierStart(letter) || IsDigit(letter);
    }

    /// Letters, digits and `_`, not empty, no digit first
    [[nodiscard]] constexpr bool IsIdentifier(StringView text) noexcept {
        if (text.empty() || !IsIdentifierStart(text.front())) {
            return false;
        }
        for (const char letter : text) {
            if (!IsIdentifierPart(letter)) {
                return false;
            }
        }
        return true;
    }

    [[nodiscard]] inline String ToLowerString(StringView text) {
        String lowered;
        lowered.reserve(text.size());
        for (const char letter : text) {
            lowered.push_back(ToLower(letter));
        }
        return lowered;
    }

    [[nodiscard]] constexpr bool EqualsIgnoreCase(StringView left, StringView right) noexcept {
        if (left.size() != right.size()) {
            return false;
        }
        for (size_t i = 0; i < left.size(); ++i) {
            if (ToLower(left[i]) != ToLower(right[i])) {
                return false;
            }
        }
        return true;
    }

    /// True when @p text starts with @p prefix in any case
    [[nodiscard]] constexpr bool StartsWithIgnoreCase(StringView text, StringView prefix) noexcept {
        return text.size() >= prefix.size() && EqualsIgnoreCase(text.substr(0, prefix.size()), prefix);
    }

    /// True when @p text ends with @p suffix in any case
    [[nodiscard]] constexpr bool EndsWithIgnoreCase(StringView text, StringView suffix) noexcept {
        return text.size() >= suffix.size() && EqualsIgnoreCase(text.substr(text.size() - suffix.size()), suffix);
    }

    /// True when @p text holds @p part in any case; every text holds an empty @p part
    [[nodiscard]] constexpr bool ContainsIgnoreCase(StringView text, StringView part) noexcept {
        for (size_t start = 0; start + part.size() <= text.size(); ++start) {
            if (EqualsIgnoreCase(text.substr(start, part.size()), part)) {
                return true;
            }
        }
        return false;
    }

    /// @p text without the characters of @p blanks at both ends. An all-blank @p text gives an empty view at its end, never a null one: a caller
    /// may subtract `data()` to find the place in the source
    [[nodiscard]] constexpr StringView Trim(StringView text, StringView blanks) noexcept {
        const size_t first = text.find_first_not_of(blanks);
        if (first == StringView::npos) {
            return text.substr(text.size());
        }
        return text.substr(first, text.find_last_not_of(blanks) - first + 1);
    }

    /// @p text without the characters of @p blanks at its end; a view from the same start
    [[nodiscard]] constexpr StringView TrimEnd(StringView text, StringView blanks) noexcept {
        const size_t last = text.find_last_not_of(blanks);
        return text.substr(0, last == StringView::npos ? 0 : last + 1);
    }

    /// The spaces and tabs at both ends of a header value
    [[nodiscard]] constexpr StringView TrimBlanks(StringView text) noexcept {
        return Trim(text, kHeaderBlanks);
    }

    /// Spaces, tabs and line breaks at both ends
    [[nodiscard]] constexpr StringView TrimWhitespace(StringView text) noexcept {
        return Trim(text, kWhitespace);
    }

    /// The port @p digits spell: 1 to `kMaxPortDigits` decimal digits and a value of 1..`kMaxPort`, nothing else (no sign, no blank)
    [[nodiscard]] constexpr Optional<uint16_t> ParsePort(StringView digits) noexcept {
        if (digits.empty() || digits.size() > kMaxPortDigits) {
            return std::nullopt;
        }
        uint32_t value = 0;
        for (const char digit : digits) {
            if (!IsDigit(digit)) {
                return std::nullopt;
            }
            value = value * 10 + static_cast<uint32_t>(digit - '0');
        }
        if (value == 0 || value > kMaxPort) {
            return std::nullopt;
        }
        return static_cast<uint16_t>(value);
    }

    [[nodiscard]] constexpr bool IsPort(StringView text) noexcept {
        return ParsePort(text).has_value();
    }

}  // namespace BECore::AsciiText
