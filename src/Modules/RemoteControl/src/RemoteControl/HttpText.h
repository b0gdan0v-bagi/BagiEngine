#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstddef>
#include <cstdint>
#include <expected>

/// The grammar of an HTTP head that every reader of the module shares: a head that two of them understand differently is how
/// one request hides another. A new rule belongs here, not in one reader.
namespace BECore {

    /// Whether @p text is a token (RFC 9110, "tchar"): a method or a header name
    [[nodiscard]] bool IsHttpToken(StringView text);

    /// Whether @p text is visible ASCII alone, at least one character: no blank, no control character
    [[nodiscard]] bool IsHttpVisible(StringView text);

    /// Whether @p text may be the value of a header: tabs, spaces, visible characters and bytes over 0x7F. Empty fits
    [[nodiscard]] bool IsHttpValue(StringView text);

    /// The number of a `Content-Length`; nullopt for anything but digits. A number too large to hold is the largest there is,
    /// which is over every limit
    [[nodiscard]] Optional<size_t> ParseContentLength(StringView text);

    /// What ends a line of a head
    CORE_ENUM(HttpLineEnd, uint8_t,
              CrLf,      ///< CR LF alone: a CR or an LF by itself stays in its line, where it is a control character
              CrLfOrLf)  ///< a bare LF ends a line too (RFC 9112, 2.2)

    /// The first line of @p rest without its end, taken off @p rest. A text with no line end is one line
    [[nodiscard]] StringView TakeHttpLine(StringView& rest, HttpLineEnd lineEnd);

    /// Why a header line is refused
    CORE_ENUM(HttpLineFault, uint8_t,
              Folded,            ///< it starts with a blank
              NoName,            ///< no colon, or what is before it is no token (a blank before the colon included)
              ControlCharacter)  ///< in the value

    /// A header line as it was read, pointing into the head
    struct HttpHeaderLine {
        /// As written; empty only for the empty line that ends a head
        StringView name;
        /// Without the blanks around it
        StringView value;

        [[nodiscard]] bool IsEnd() const {
            return name.empty();
        }
    };

    /// Takes one header line off @p rest, which must not be empty. What follows the empty line is for the caller to judge
    [[nodiscard]] std::expected<HttpHeaderLine, HttpLineFault> ReadHttpHeaderLine(StringView& rest, HttpLineEnd lineEnd);

}  // namespace BECore
