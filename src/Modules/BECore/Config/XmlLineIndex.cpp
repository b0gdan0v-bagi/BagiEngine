#include "XmlLineIndex.h"

#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        /// The characters XML takes as white space
        constexpr StringView kXmlBlanks = " \t\r\n";

    }  // namespace

    void XmlLineIndex::Assign(StringView text) {
        _text.assign(text.data(), text.size());
        _lineEnds.clear();
        _lineEnds.reserve(static_cast<size_t>(eastl::count(text.begin(), text.end(), '\n')));
        for (size_t i = 0; i < text.size(); ++i) {
            if (text[i] == '\n') {
                _lineEnds.push_back(static_cast<uint32_t>(i));
            }
        }
        _isAssigned = true;
    }

    void XmlLineIndex::Clear() {
        _text.clear();
        _lineEnds.clear();
        _isAssigned = false;
    }

    int32_t XmlLineIndex::LineOf(pugi::xml_node node) const {
        ptrdiff_t offset = node.offset_debug();
        if (offset < 0) {
            return 0;
        }
        if (node.type() == pugi::node_pcdata || node.type() == pugi::node_cdata) {
            // pugixml starts a text at the blanks before it. They are looked for in the source: the value has the references resolved
            while (static_cast<size_t>(offset) < _text.size() && kXmlBlanks.find(_text[static_cast<size_t>(offset)]) != StringView::npos) {
                ++offset;
            }
        }
        return LineAt(offset);
    }

    int32_t XmlLineIndex::LineAt(ptrdiff_t offset) const {
        if (!_isAssigned || offset < 0) {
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
        pugi::xml_parse_result result = document.load_buffer(data, size, flags | pugi::parse_fragment, encoding);
        if (result && result.encoding == pugi::encoding_utf8) {
            // In a fragment pugixml takes a '<' that ends a text outside the root, which a plain load refuses. It reads up to the first NUL
            const StringView text(static_cast<const char*>(data), size);
            const StringView read = text.substr(0, text.find('\0'));
            if (!read.empty() && read.back() == '<') {
                result.status = pugi::status_unrecognized_tag;
                result.offset = static_cast<ptrdiff_t>(read.size() - 1);
            }
        }
        if (result && !document.document_element()) {
            result.status = pugi::status_no_document_element;
            result.offset = size > 0 ? static_cast<ptrdiff_t>(size - 1) : 0;
        }
        return result;
    }

}  // namespace BECore
