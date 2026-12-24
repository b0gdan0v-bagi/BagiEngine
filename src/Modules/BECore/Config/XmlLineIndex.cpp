#include "XmlLineIndex.h"

#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        /// The characters XML takes as white space
        constexpr StringView kXmlBlanks = " \t\r\n";

        /// The offset of a '<' that ends the text up to its first NUL, which is where pugixml stops reading; npos without one
        size_t TrailingTagOpen(const void* data, size_t size) {
            const StringView text(static_cast<const char*>(data), size);
            const StringView read = text.substr(0, text.find('\0'));
            return !read.empty() && read.back() == '<' ? read.size() - 1 : StringView::npos;
        }

        /// A fragment parse takes what a plain load refuses: a '<' that ends a text outside the root (@p trailing, of a UTF-8 text) and no element at all
        void RefuseWhatPlainLoadRefuses(pugi::xml_parse_result& result, const pugi::xml_document& document, size_t size, size_t trailing) {
            if (result && result.encoding == pugi::encoding_utf8 && trailing != StringView::npos) {
                result.status = pugi::status_unrecognized_tag;
                result.offset = static_cast<ptrdiff_t>(trailing);
            }
            if (result && !document.document_element()) {
                result.status = pugi::status_no_document_element;
                result.offset = size > 0 ? static_cast<ptrdiff_t>(size - 1) : 0;
            }
        }

    }  // namespace

    void XmlLineIndex::Assign(StringView text) {
        const auto lineEnds = static_cast<size_t>(eastl::count(text.begin(), text.end(), '\n'));
        _lineEnds.clear();
        _lineEnds.reserve(lineEnds);
        _inkEnds.clear();
        _inkEnds.reserve(lineEnds + 1);
        uint32_t inkEnd = 0;
        for (size_t i = 0; i < text.size(); ++i) {
            if (text[i] == '\n') {
                _lineEnds.push_back(static_cast<uint32_t>(i));
                _inkEnds.push_back(inkEnd);
            } else if (kXmlBlanks.find(text[i]) == StringView::npos) {
                inkEnd = static_cast<uint32_t>(i + 1);
            }
        }
        _inkEnds.push_back(inkEnd);
    }

    void XmlLineIndex::Clear() {
        _lineEnds.clear();
        _inkEnds.clear();
    }

    int32_t XmlLineIndex::LineOf(pugi::xml_node node) const {
        const ptrdiff_t offset = node.offset_debug();
        if (offset >= 0 && !_inkEnds.empty() && (node.type() == pugi::node_pcdata || node.type() == pugi::node_cdata)) {
            // pugixml starts a text at the blanks before it: its line is the first that has something to show past that place
            const auto line = eastl::upper_bound(_inkEnds.begin(), _inkEnds.end(), static_cast<uint32_t>(offset));
            return static_cast<int32_t>(eastl::min(line, _inkEnds.end() - 1) - _inkEnds.begin()) + 1;
        }
        return LineAt(offset);
    }

    int32_t XmlLineIndex::LineAt(ptrdiff_t offset) const {
        if (_inkEnds.empty() || offset < 0) {
            return 0;
        }
        const auto end = eastl::lower_bound(_lineEnds.begin(), _lineEnds.end(), static_cast<size_t>(offset));
        return static_cast<int32_t>(end - _lineEnds.begin()) + 1;
    }

    bool IsXmlText(pugi::xml_node node) {
        if (node.type() != pugi::node_pcdata && node.type() != pugi::node_cdata) {
            return false;
        }
        return StringView(node.value()).find_first_not_of(kXmlBlanks) != StringView::npos;
    }

    pugi::xml_parse_result LoadXmlKeepingOuterText(pugi::xml_document& document, const void* data, size_t size, pugi::xml_encoding encoding, unsigned flags) {
        const size_t trailing = TrailingTagOpen(data, size);
        pugi::xml_parse_result result = document.load_buffer(data, size, flags | pugi::parse_fragment, encoding);
        RefuseWhatPlainLoadRefuses(result, document, size, trailing);
        return result;
    }

    pugi::xml_parse_result LoadXmlKeepingOuterTextInPlace(pugi::xml_document& document, char* data, size_t size, pugi::xml_encoding encoding, unsigned flags) {
        const size_t trailing = TrailingTagOpen(data, size);
        // The NUL is part of the buffer, as in the copy load_buffer makes: the parser gives up the last character of what it gets
        pugi::xml_parse_result result = document.load_buffer_inplace_own(data, size + 1, flags | pugi::parse_fragment, encoding);
        RefuseWhatPlainLoadRefuses(result, document, size, trailing);
        return result;
    }

}  // namespace BECore
