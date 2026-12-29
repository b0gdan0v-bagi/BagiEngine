#pragma once

#include <BECore/Migrate/XmlTextDocument.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace BECore::Migrate {

    [[deprecated("use Utf8::WithoutByteOrderMark")]] inline constexpr StringView kByteOrderMark = "\xEF\xBB\xBF";

    /// Reads one text into the elements of a document; one object, one call. Only the model itself uses it
    class XmlTextParser {
    public:
        /// @p source must outlive the parser
        XmlTextParser(XmlTextDocument& document, StringView source);

        /// Fills the prolog, the root and the epilog of the document
        std::expected<void, XmlTextError> ParseDocument();
        /**
         * @brief One element with whitespace around it, to be put below an element at depth @p parentDepth
         *
         * The element is detached; its Line() and Column() are places in the source
         */
        std::expected<XmlTextElement*, XmlTextError> ParseFragment(size_t parentDepth);

    private:
        /// What a step returns in place of an offset when it recorded _error
        static constexpr size_t kFailed = StringView::npos;

        struct Position {
            uint32_t line = 1;
            uint32_t column = 1;
        };

        [[nodiscard]] Position Locate(size_t offset);
        [[nodiscard]] bool IsAt(size_t offset, StringView text) const;
        [[nodiscard]] size_t SkipWhitespace(size_t offset) const;
        /// The end of the name that starts at @p offset, or @p offset when none does
        [[nodiscard]] size_t MatchName(size_t offset) const;

        size_t Fail(String message, size_t offset);
        size_t FailAt(String message, const XmlTextElement& element);
        /// Past @p terminator, which is searched from @p skip bytes after @p offset
        size_t FindEnd(StringView terminator, size_t offset, size_t skip, StringView what);
        size_t SkipDoctype(size_t offset);
        size_t ParseStartTag(size_t offset, size_t depth, XmlTextElement*& element);
        /// The element at @p offset with all it holds
        size_t ParseElement(size_t offset, size_t parentDepth, XmlTextElement*& element);

        XmlTextDocument& _document;
        StringView _source;
        XmlTextError _error;
        size_t _located = 0;  ///< The offset _position stands at
        Position _position;
    };

}  // namespace BECore::Migrate
