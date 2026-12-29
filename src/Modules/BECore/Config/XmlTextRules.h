#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/AsciiText.h>

/// The rules of XML as text, shared by everything that reads or writes it without a parser: the migration's text model and the patch of a
/// config both keep the bytes of a file, so they have to agree on what a name is and how a value is spelled
namespace BECore {

    struct XmlNamedEntity {
        StringView reference;
        char character = '\0';
    };

    inline constexpr XmlNamedEntity kXmlNamedEntities[] = {{"&amp;", '&'}, {"&lt;", '<'}, {"&gt;", '>'}, {"&quot;", '"'}, {"&apos;", '\''}};

    /// A byte of a multi-byte code point counts as a letter: names are not checked beyond ASCII
    [[nodiscard]] constexpr bool IsXmlNameStart(char c) noexcept {
        constexpr uint8_t kFirstNonAscii = 0x80;
        return AsciiText::IsAlpha(c) || c == '_' || c == ':' || static_cast<uint8_t>(c) >= kFirstNonAscii;
    }

    [[nodiscard]] constexpr bool IsXmlNamePart(char c) noexcept {
        return IsXmlNameStart(c) || AsciiText::IsDigit(c) || c == '.' || c == '-';
    }

    /// A control character XML 1.0 allows in no text, not even as a reference
    [[nodiscard]] constexpr bool IsForbiddenXmlControl(char c) noexcept {
        return static_cast<uint8_t>(c) < AsciiText::kFirstPrintable && c != '\t' && c != '\n' && c != '\r';
    }

    /// Appends @p value as it is written between @p quote marks. Every control character becomes a numeric reference, so that a parser folds
    /// none and no raw one reaches a file
    void AppendXmlEscaped(String& out, StringView value, char quote);

}  // namespace BECore
