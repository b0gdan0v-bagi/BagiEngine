#pragma once

#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>
#include <pugixml.hpp>

namespace BECore {

    /**
     * @brief The lines of the text a pugi document was parsed from, for the nodes pugixml knows the offset of
     *
     * Keeps no text, only where its lines end, so the source may go. The offsets are those of a parse of exactly this text as UTF-8: a text of another
     * encoding is converted before it is parsed and gets no index. Lines count from 1 and end at '\n'; 0 means no line.
     */
    class XmlLineIndex {
    public:
        XmlLineIndex() = default;

        explicit XmlLineIndex(StringView text) {
            Assign(text);
        }

        /// Replaces the index by the one of @p text
        void Assign(StringView text);

        /// Back to no index: every answer is 0
        void Clear();

        /// The line of @p node, of a text the line of its first character that is no blank. 0 for no node, and for one pugixml has no offset of (a copied or an appended node)
        [[nodiscard]] int32_t LineOf(pugi::xml_node node) const;

        /// The line of the byte at @p offset, as a parse failure gives it; an offset past the end is on the last line
        [[nodiscard]] int32_t LineAt(ptrdiff_t offset) const;

    private:
        Vector<uint32_t> _lineEnds;  // the offset of every '\n', ascending
        // Per line, the offset just past the last character that is no blank up to the end of it. Empty without an index
        Vector<uint32_t> _inkEnds;
    };

    /// Whether @p node is a text or a CDATA section that holds more than blanks
    [[nodiscard]] bool IsXmlText(pugi::xml_node node);

    /**
     * @brief pugi's load_buffer with @p flags that also keeps the text outside the root element in the document
     *
     * What a plain load refuses in UTF-8 stays refused, and a text with no element is status_no_document_element; the document may then hold
     * nodes. The offsets of the nodes are those of @p data.
     */
    [[nodiscard]] pugi::xml_parse_result LoadXmlKeepingOuterText(pugi::xml_document& document, const void* data, size_t size, pugi::xml_encoding encoding, unsigned flags = pugi::parse_default);

    /**
     * @brief LoadXmlKeepingOuterText over a block the document takes over and parses in place, so the text is not copied
     *
     * @p data is of pugixml's allocation function and has a NUL at data[size]; it is the document's from the call on, also when the
     * parse fails. The parse writes into it: what a caller wants of the text is read before.
     */
    [[nodiscard]] pugi::xml_parse_result LoadXmlKeepingOuterTextInPlace(pugi::xml_document& document, char* data, size_t size, pugi::xml_encoding encoding, unsigned flags = pugi::parse_default);

}  // namespace BECore
