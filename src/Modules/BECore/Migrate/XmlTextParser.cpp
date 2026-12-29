#include "XmlTextParser.h"

#include <BECore/Text/Utf8.h>
#include <BECore/Utils/AsciiText.h>

namespace BECore::Migrate {

    namespace {

        constexpr StringView kDoctypeOpen = "<!DOCTYPE";
        constexpr StringView kCommentOpen = "<!--";
        constexpr StringView kCommentClose = "-->";
        constexpr StringView kCDataOpen = "<![CDATA[";
        constexpr StringView kCDataClose = "]]>";
        constexpr StringView kInstructionOpen = "<?";
        constexpr StringView kInstructionClose = "?>";

        constexpr uint8_t kContinuationMask = 0xC0;
        constexpr uint8_t kContinuationTag = 0x80;

        /// A byte of a multi-byte code point counts as a letter: names are not checked beyond ASCII
        bool IsNameStart(char c) {
            return AsciiText::IsAlpha(c) || c == '_' || c == ':' || static_cast<uint8_t>(c) >= kContinuationTag;
        }

        bool IsNameRest(char c) {
            return IsNameStart(c) || AsciiText::IsDigit(c) || c == '.' || c == '-';
        }

    }  // namespace

    XmlTextParser::XmlTextParser(XmlTextDocument& document, StringView source) : _document(document), _source(source) {}

    XmlTextParser::Position XmlTextParser::Locate(size_t offset) {
        if (offset < _located) {
            _located = 0;
            _position = {};
        }
        // Counted from the last place asked about, so that the places of all elements cost one pass
        for (; _located < offset && _located < _source.size(); ++_located) {
            const char c = _source[_located];
            if (c == '\n') {
                ++_position.line;
                _position.column = 1;
            } else if ((static_cast<uint8_t>(c) & kContinuationMask) != kContinuationTag) {
                ++_position.column;
            }
        }
        return _position;
    }

    bool XmlTextParser::IsAt(size_t offset, StringView text) const {
        return offset <= _source.size() && _source.substr(offset, text.size()) == text;
    }

    size_t XmlTextParser::SkipWhitespace(size_t offset) const {
        while (offset < _source.size() && AsciiText::kWhitespace.find(_source[offset]) != StringView::npos) {
            ++offset;
        }
        return offset;
    }

    size_t XmlTextParser::MatchName(size_t offset) const {
        if (offset >= _source.size() || !IsNameStart(_source[offset])) {
            return offset;
        }
        ++offset;
        while (offset < _source.size() && IsNameRest(_source[offset])) {
            ++offset;
        }
        return offset;
    }

    size_t XmlTextParser::Fail(String message, size_t offset) {
        const Position position = Locate(offset);
        _error = {std::move(message), position.line, position.column};
        return kFailed;
    }

    size_t XmlTextParser::FailAt(String message, const XmlTextElement& element) {
        _error = {std::move(message), element._line, element._column};
        return kFailed;
    }

    size_t XmlTextParser::FindEnd(StringView terminator, size_t offset, size_t skip, StringView what) {
        const size_t end = _source.find(terminator, offset + skip);
        if (end == StringView::npos) {
            return Fail(Format("{} is not closed", what), offset);
        }
        return end + terminator.size();
    }

    size_t XmlTextParser::SkipDoctype(size_t offset) {
        int depth = 0;
        char quote = '\0';
        for (size_t i = offset + kDoctypeOpen.size(); i < _source.size(); ++i) {
            const char c = _source[i];
            if (quote != '\0') {
                if (c == quote) {
                    quote = '\0';
                }
            } else if (c == '"' || c == '\'') {
                quote = c;
            } else if (c == '[') {
                ++depth;
            } else if (c == ']') {
                --depth;
            } else if (c == '>' && depth <= 0) {
                return i + 1;
            }
        }
        return Fail("the DOCTYPE is not closed", offset);
    }

    std::expected<void, XmlTextError> XmlTextParser::ParseDocument() {
        size_t pos = _source.size() - Utf8::WithoutByteOrderMark(_source).size();
        while (true) {
            pos = SkipWhitespace(pos);
            if (IsAt(pos, kInstructionOpen)) {
                pos = FindEnd(kInstructionClose, pos, kInstructionOpen.size(), "a processing instruction");
            } else if (IsAt(pos, kCommentOpen)) {
                pos = FindEnd(kCommentClose, pos, kCommentOpen.size(), "a comment");
            } else if (IsAt(pos, kDoctypeOpen)) {
                pos = SkipDoctype(pos);
            } else if (pos >= _source.size()) {
                pos = Fail("no root element", pos);
            } else if (_source[pos] == '<' && !IsAt(pos, "</") && !IsAt(pos, "<!")) {
                break;
            } else {
                pos = Fail("text or markup before the root element", pos);
            }
            if (pos == kFailed) {
                return std::unexpected(std::move(_error));
            }
        }

        XmlTextElement* root = nullptr;
        const size_t end = ParseElement(pos, 0, root);
        if (end == kFailed) {
            return std::unexpected(std::move(_error));
        }

        size_t tail = end;
        while (true) {
            tail = SkipWhitespace(tail);
            if (tail >= _source.size()) {
                break;
            }
            if (IsAt(tail, kInstructionOpen)) {
                tail = FindEnd(kInstructionClose, tail, kInstructionOpen.size(), "a processing instruction");
            } else if (IsAt(tail, kCommentOpen)) {
                tail = FindEnd(kCommentClose, tail, kCommentOpen.size(), "a comment");
            } else {
                tail = Fail("content after the root element", tail);
            }
            if (tail == kFailed) {
                return std::unexpected(std::move(_error));
            }
        }

        _document._prolog = String(_source.substr(0, pos));
        _document._epilog = String(_source.substr(end));
        _document._root = root;
        return {};
    }

    std::expected<XmlTextElement*, XmlTextError> XmlTextParser::ParseFragment(size_t parentDepth) {
        const size_t pos = SkipWhitespace(0);
        if (pos >= _source.size() || _source[pos] != '<') {
            Fail("an element expected", pos);
            return std::unexpected(std::move(_error));
        }
        XmlTextElement* element = nullptr;
        const size_t end = ParseElement(pos, parentDepth, element);
        if (end == kFailed) {
            return std::unexpected(std::move(_error));
        }
        if (SkipWhitespace(end) < _source.size()) {
            Fail("content after the element", end);
            return std::unexpected(std::move(_error));
        }
        return element;
    }

    size_t XmlTextParser::ParseElement(size_t offset, size_t parentDepth, XmlTextElement*& element) {
        size_t pos = ParseStartTag(offset, parentDepth + 1, element);
        if (pos == kFailed || element->_selfClosing) {
            return pos;
        }
        // The open elements, the innermost last
        Vector<XmlTextElement*> open{element};
        while (!open.empty()) {
            XmlTextElement& top = *open.back();
            const size_t next = _source.find('<', pos);
            if (next == StringView::npos) {
                return FailAt(Format("the element <{}> is not closed", top._name), top);
            }
            if (next > pos) {
                top._children.push_back({XmlTextNodeKind::Text, String(_source.substr(pos, next - pos))});
            }
            pos = next;

            XmlTextNodeKind kind = XmlTextNodeKind::Element;
            size_t end = 0;
            if (IsAt(pos, kCommentOpen)) {
                kind = XmlTextNodeKind::Comment;
                end = FindEnd(kCommentClose, pos, kCommentOpen.size(), "a comment");
            } else if (IsAt(pos, kCDataOpen)) {
                kind = XmlTextNodeKind::CData;
                end = FindEnd(kCDataClose, pos, kCDataOpen.size(), "a CDATA section");
            } else if (IsAt(pos, kInstructionOpen)) {
                kind = XmlTextNodeKind::ProcessingInstruction;
                end = FindEnd(kInstructionClose, pos, kInstructionOpen.size(), "a processing instruction");
            } else if (IsAt(pos, "</")) {
                const size_t nameStart = pos + 2;
                const size_t nameEnd = MatchName(nameStart);
                if (_source.substr(nameStart, nameEnd - nameStart) != StringView(top._name)) {
                    return Fail(Format("the end tag does not close <{}> (opened at {}:{})", top._name, top._line, top._column), pos);
                }
                const size_t padEnd = SkipWhitespace(nameEnd);
                if (padEnd >= _source.size() || _source[padEnd] != '>') {
                    return Fail("'>' expected in the end tag", padEnd);
                }
                top._endPad = String(_source.substr(nameEnd, padEnd - nameEnd));
                pos = padEnd + 1;
                open.pop_back();
                continue;
            } else if (IsAt(pos, "<!")) {
                return Fail("a declaration inside an element", pos);
            } else {
                XmlTextElement* child = nullptr;
                pos = ParseStartTag(pos, parentDepth + open.size() + 1, child);
                if (pos == kFailed) {
                    return kFailed;
                }
                child->_parent = &top;
                top._children.push_back({XmlTextNodeKind::Element, {}, child});
                if (!child->_selfClosing) {
                    open.push_back(child);
                }
                continue;
            }
            if (end == kFailed) {
                return kFailed;
            }
            top._children.push_back({kind, String(_source.substr(pos, end - pos))});
            pos = end;
        }
        return pos;
    }

    size_t XmlTextParser::ParseStartTag(size_t offset, size_t depth, XmlTextElement*& element) {
        const size_t size = _source.size();
        const size_t nameEnd = MatchName(offset + 1);
        if (nameEnd == offset + 1) {
            return Fail("an element name expected after '<'", offset + 1);
        }
        if (depth > ReaderLimits::kMaxXmlNesting) {
            return Fail(Format("elements nested deeper than {} levels", ReaderLimits::kMaxXmlNesting), offset);
        }
        element = &_document.CreateElement(_source.substr(offset + 1, nameEnd - offset - 1));
        const Position position = Locate(offset);
        element->_line = position.line;
        element->_column = position.column;

        // A tag of untrusted input may repeat thousands of names, too many to compare each with each
        HashSet<StringView> names;
        size_t p = nameEnd;
        while (true) {
            const size_t leadStart = p;
            p = SkipWhitespace(p);
            const StringView lead = _source.substr(leadStart, p - leadStart);
            if (p >= size) {
                return Fail(Format("the start tag of <{}> is not closed", element->_name), offset);
            }
            if (_source[p] == '>') {
                element->_tail = String(lead);
                return p + 1;
            }
            if (_source[p] == '/') {
                if (!IsAt(p, "/>")) {
                    return Fail("'>' expected after '/'", p + 1);
                }
                element->_tail = String(lead);
                element->_selfClosing = true;
                return p + 2;
            }
            if (lead.empty()) {
                return Fail("whitespace expected between attributes", p);
            }

            const size_t attributeEnd = MatchName(p);
            if (attributeEnd == p) {
                return Fail("an attribute name expected", p);
            }
            const StringView name = _source.substr(p, attributeEnd - p);
            if (!names.insert(name).second) {
                return Fail(Format("the attribute {} is repeated in <{}>", name, element->_name), p);
            }
            const size_t equalsStart = attributeEnd;
            p = SkipWhitespace(attributeEnd);
            if (p >= size || _source[p] != '=') {
                return Fail(Format("'=' expected after the attribute {}", name), p);
            }
            p = SkipWhitespace(p + 1);
            const StringView equals = _source.substr(equalsStart, p - equalsStart);
            if (p >= size || (_source[p] != '"' && _source[p] != '\'')) {
                return Fail(Format("a quoted value expected for the attribute {}", name), p);
            }
            const char quote = _source[p];
            const size_t end = _source.find(quote, p + 1);
            if (end == StringView::npos) {
                return Fail(Format("the value of the attribute {} is not closed", name), p);
            }
            const StringView raw = _source.substr(p + 1, end - p - 1);
            if (const size_t less = raw.find('<'); less != StringView::npos) {
                return Fail(Format("'<' in the value of the attribute {}", name), p + 1 + less);
            }
            element->_attributes.push_back({String(lead), String(name), String(equals), String(raw), quote});
            p = end + 1;
        }
    }

}  // namespace BECore::Migrate
