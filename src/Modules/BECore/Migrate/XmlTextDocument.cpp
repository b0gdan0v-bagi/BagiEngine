#include "XmlTextDocument.h"

#include <BECore/Migrate/XmlTextParser.h>
#include <BECore/Text/Utf8.h>
#include <BECore/Utils/AsciiText.h>

namespace BECore::Migrate {

    namespace {

        constexpr StringView kDefaultIndentUnit = "  ";
        constexpr StringView kDefaultTailOfOpenedEmpty = " ";
        constexpr StringView kIndentCharacters = " \t";

        struct NamedEntity {
            StringView reference;
            char value;
        };
        constexpr NamedEntity kNamedEntities[] = {{"&lt;", '<'}, {"&gt;", '>'}, {"&amp;", '&'}, {"&quot;", '"'}, {"&apos;", '\''}};

        constexpr StringView kDecimalReference = "&#";
        constexpr StringView kHexReference = "&#x";
        constexpr uint32_t kDecimalBase = 10;
        constexpr uint32_t kHexBase = 16;
        constexpr char32_t kSurrogateFirst = 0xD800;
        constexpr char32_t kSurrogateLast = 0xDFFF;

        uint32_t DigitValue(char c) {
            return AsciiText::IsDigit(c) ? static_cast<uint32_t>(c - '0') : static_cast<uint32_t>(AsciiText::ToLower(c) - 'a') + kDecimalBase;
        }

        /// Appends what the reference at the start of @p text names and returns its length; 0 when it is none the model resolves
        size_t AppendReference(StringView text, String& out) {
            for (const NamedEntity& entity : kNamedEntities) {
                if (text.starts_with(entity.reference)) {
                    out.push_back(entity.value);
                    return entity.reference.size();
                }
            }
            if (!text.starts_with(kDecimalReference)) {
                return 0;
            }
            const bool hex = text.starts_with(kHexReference);
            const size_t first = hex ? kHexReference.size() : kDecimalReference.size();
            size_t i = first;
            char32_t codePoint = 0;
            for (; i < text.size() && (hex ? AsciiText::IsHexDigit(text[i]) : AsciiText::IsDigit(text[i])); ++i) {
                // Stops growing past the last code point, so a long run of digits cannot wrap around to a valid one
                if (codePoint <= Utf8::kMaxCodePoint) {
                    codePoint = codePoint * (hex ? kHexBase : kDecimalBase) + DigitValue(text[i]);
                }
            }
            const bool surrogate = codePoint >= kSurrogateFirst && codePoint <= kSurrogateLast;
            if (i == first || i >= text.size() || text[i] != ';' || surrogate || codePoint > Utf8::kMaxCodePoint) {
                return 0;
            }
            Utf8::Append(out, codePoint);
            return i + 1;
        }

        String DecodeAttribute(StringView raw) {
            String out;
            out.reserve(raw.size());
            size_t i = 0;
            while (i < raw.size()) {
                const char c = raw[i];
                if (c == '\r' && i + 1 < raw.size() && raw[i + 1] == '\n') {
                    out.push_back(' ');
                    i += 2;
                    continue;
                }
                if (c == '\r' || c == '\n' || c == '\t') {
                    out.push_back(' ');
                    ++i;
                    continue;
                }
                if (c == '&') {
                    if (const size_t length = AppendReference(raw.substr(i), out); length != 0) {
                        i += length;
                        continue;
                    }
                }
                out.push_back(c);
                ++i;
            }
            return out;
        }

        /// The blanks that stand between the last line break of @p text and its end; none when something else follows the break
        Optional<StringView> TrailingIndent(StringView text, bool startCounts) {
            const size_t last = text.find_last_not_of(kIndentCharacters);
            if (last == StringView::npos) {
                return startCounts ? Optional<StringView>(text) : std::nullopt;
            }
            if (text[last] != '\n') {
                return std::nullopt;
            }
            return text.substr(last + 1);
        }

        /// The indentation of the node at @p index, read from the text before it
        Optional<StringView> IndentBefore(Span<const XmlTextNode> nodes, size_t index) {
            if (index == 0 || nodes[index - 1].kind != XmlTextNodeKind::Text) {
                return std::nullopt;
            }
            return TrailingIndent(nodes[index - 1].text, false);
        }

        size_t IndexOf(const Vector<XmlTextNode>& nodes, const XmlTextElement& element) {
            for (size_t i = 0; i < nodes.size(); ++i) {
                if (nodes[i].element == &element) {
                    return i;
                }
            }
            return nodes.size();
        }

        /// The count of the nodes up to the last one that is not blank
        size_t ContentEnd(const Vector<XmlTextNode>& nodes) {
            size_t end = nodes.size();
            while (end > 0 && nodes[end - 1].IsBlank()) {
                --end;
            }
            return end;
        }

        XmlTextNode TextNode(StringView newline, StringView indent) {
            XmlTextNode node{XmlTextNodeKind::Text, String(newline)};
            node.text.append(indent.data(), indent.size());
            return node;
        }

        /// @p fragment without the whitespace around it, its line breaks written as @p newline and followed by @p indent
        String IndentFragment(StringView fragment, StringView newline, StringView indent) {
            const StringView trimmed = AsciiText::TrimWhitespace(fragment);
            String out;
            out.reserve(trimmed.size());
            for (size_t i = 0; i < trimmed.size(); ++i) {
                if (trimmed[i] == '\r' && i + 1 < trimmed.size() && trimmed[i + 1] == '\n') {
                    continue;
                }
                if (trimmed[i] == '\n') {
                    out.append(newline.data(), newline.size());
                    out.append(indent.data(), indent.size());
                } else {
                    out.push_back(trimmed[i]);
                }
            }
            return out;
        }

        /// The line of the first byte that is no part of a UTF-8 sequence, or nullopt
        Optional<uint32_t> FindBadUtf8(StringView bytes) {
            uint32_t line = 1;
            size_t pos = 0;
            while (pos < bytes.size()) {
                const size_t start = pos;
                const char32_t codePoint = Utf8::DecodeNext(bytes, pos);
                // A replacement character the text really holds takes more than the one byte a bad sequence consumes
                if (codePoint == Utf8::kReplacement && pos - start == 1) {
                    return line;
                }
                if (codePoint == U'\n') {
                    ++line;
                }
            }
            return std::nullopt;
        }

    }  // namespace

    String XmlTextError::ToString() const {
        return Format("{}:{}: {}", line, column, message);
    }

    String EscapeXmlAttribute(StringView value, char quote) {
        String out;
        out.reserve(value.size());
        for (const char c : value) {
            if (c == '&') {
                out += "&amp;";
            } else if (c == '<') {
                out += "&lt;";
            } else if (c == quote) {
                out += quote == '"' ? "&quot;" : "&apos;";
            } else if (c == '\r') {
                out += "&#13;";
            } else if (c == '\n') {
                out += "&#10;";
            } else if (c == '\t') {
                out += "&#9;";
            } else {
                out.push_back(c);
            }
        }
        return out;
    }

    bool XmlTextNode::IsBlank() const {
        return kind == XmlTextNodeKind::Text && AsciiText::TrimWhitespace(text).empty();
    }

    // =============================================================================
    // XmlTextElement
    // =============================================================================

    XmlTextElement::XmlTextElement(PassKey<XmlTextDocument>, XmlTextDocument& document, StringView name) : _document(&document), _name(name) {}

    Span<const XmlTextNode> XmlTextElement::Children() const {
        return {_children.data(), _children.size()};
    }

    Vector<XmlTextElement*> XmlTextElement::Elements() const {
        Vector<XmlTextElement*> elements;
        for (const XmlTextNode& node : _children) {
            if (node.element != nullptr) {
                elements.push_back(node.element);
            }
        }
        return elements;
    }

    XmlTextElement* XmlTextElement::Child(StringView name) const {
        for (const XmlTextNode& node : _children) {
            if (node.element != nullptr && StringView(node.element->_name) == name) {
                return node.element;
            }
        }
        return nullptr;
    }

    Vector<XmlTextElement*> XmlTextElement::Descendants() {
        Vector<XmlTextElement*> found;
        Vector<XmlTextElement*> pending{this};
        while (!pending.empty()) {
            XmlTextElement* element = pending.back();
            pending.pop_back();
            found.push_back(element);
            for (size_t i = element->_children.size(); i > 0; --i) {
                if (XmlTextElement* child = element->_children[i - 1].element; child != nullptr) {
                    pending.push_back(child);
                }
            }
        }
        return found;
    }

    Vector<XmlTextElement*> XmlTextElement::FindAll(FunctionRef<bool(const XmlTextElement&)> predicate) {
        Vector<XmlTextElement*> found;
        for (XmlTextElement* element : Descendants()) {
            if (predicate(*element)) {
                found.push_back(element);
            }
        }
        return found;
    }

    const XmlTextElement::Attribute* XmlTextElement::FindAttribute(StringView name) const {
        for (const Attribute& attribute : _attributes) {
            if (StringView(attribute.name) == name) {
                return &attribute;
            }
        }
        return nullptr;
    }

    XmlTextElement::Attribute* XmlTextElement::FindAttribute(StringView name) {
        return const_cast<Attribute*>(static_cast<const XmlTextElement*>(this)->FindAttribute(name));
    }

    bool XmlTextElement::Has(StringView name) const {
        return FindAttribute(name) != nullptr;
    }

    Optional<String> XmlTextElement::Get(StringView name) const {
        const Attribute* attribute = FindAttribute(name);
        if (attribute == nullptr) {
            return std::nullopt;
        }
        return DecodeAttribute(attribute->raw);
    }

    Optional<String> XmlTextElement::GetRaw(StringView name) const {
        const Attribute* attribute = FindAttribute(name);
        if (attribute == nullptr) {
            return std::nullopt;
        }
        return attribute->raw;
    }

    Vector<String> XmlTextElement::AttributeNames() const {
        Vector<String> names;
        names.reserve(_attributes.size());
        for (const Attribute& attribute : _attributes) {
            names.push_back(attribute.name);
        }
        return names;
    }

    Vector<Pair<String, String>> XmlTextElement::Items() const {
        Vector<Pair<String, String>> items;
        items.reserve(_attributes.size());
        for (const Attribute& attribute : _attributes) {
            items.push_back({attribute.name, DecodeAttribute(attribute.raw)});
        }
        return items;
    }

    Optional<String> XmlTextElement::Indent() const {
        if (_parent == nullptr) {
            return _rootIndent;
        }
        const size_t index = IndexOf(_parent->_children, *this);
        const Optional<StringView> indent = IndentBefore(_parent->Children(), index);
        if (!indent) {
            return std::nullopt;
        }
        return String(*indent);
    }

    size_t XmlTextElement::Depth() const {
        size_t depth = 0;
        for (const XmlTextElement* element = this; element != nullptr; element = element->_parent) {
            ++depth;
        }
        return depth;
    }

    void XmlTextElement::Set(StringView name, StringView value) {
        if (Attribute* attribute = FindAttribute(name); attribute != nullptr) {
            if (StringView(DecodeAttribute(attribute->raw)) != value) {
                attribute->raw = EscapeXmlAttribute(value, attribute->quote);
            }
            return;
        }
        String lead = " ";
        for (const Attribute& existing : _attributes) {
            if (existing.lead.find('\n') != String::npos) {
                lead = existing.lead;
            }
        }
        _attributes.push_back({std::move(lead), String(name), "=", EscapeXmlAttribute(value), '"'});
    }

    bool XmlTextElement::SetRaw(StringView name, StringView raw) {
        Attribute* attribute = FindAttribute(name);
        if (attribute == nullptr || raw.find(attribute->quote) != StringView::npos || raw.find('<') != StringView::npos) {
            return false;
        }
        attribute->raw = String(raw);
        return true;
    }

    bool XmlTextElement::RenameAttribute(StringView name, StringView to) {
        Attribute* attribute = FindAttribute(name);
        if (attribute == nullptr || Has(to)) {
            return false;
        }
        attribute->name = String(to);
        return true;
    }

    bool XmlTextElement::Remove(StringView name) {
        const Attribute* attribute = FindAttribute(name);
        if (attribute == nullptr) {
            return false;
        }
        _attributes.erase(_attributes.begin() + (attribute - _attributes.data()));
        return true;
    }

    void XmlTextElement::Rename(StringView name) {
        _name = String(name);
    }

    void XmlTextElement::Expand(XmlTextElement& element, const String& indent, StringView unit, StringView newline) {
        Vector<Pair<XmlTextElement*, String>> pending{{&element, indent}};
        while (!pending.empty()) {
            const Pair<XmlTextElement*, String> next = std::move(pending.back());
            pending.pop_back();
            XmlTextElement& node = *next.first;
            const String& own = next.second;
            const Vector<XmlTextElement*> elements = node.Elements();
            if (elements.empty()) {
                continue;
            }
            String inner = own;
            inner.append(unit.data(), unit.size());
            if (elements.size() == node._children.size()) {
                Vector<XmlTextNode> laidOut;
                laidOut.reserve(elements.size() * 2 + 1);
                for (XmlTextElement* child : elements) {
                    laidOut.push_back(TextNode(newline, inner));
                    laidOut.push_back({XmlTextNodeKind::Element, {}, child});
                }
                laidOut.push_back(TextNode(newline, own));
                node._children = std::move(laidOut);
            }
            for (size_t i = 0; i < node._children.size(); ++i) {
                if (XmlTextElement* child = node._children[i].element; child != nullptr) {
                    const Optional<StringView> written = IndentBefore(node.Children(), i);
                    pending.push_back({child, written ? String(*written) : inner});
                }
            }
        }
    }

    std::expected<XmlTextElement*, XmlTextError> XmlTextElement::AddChild(StringView fragment, Optional<size_t> position, bool expand) {
        const Vector<XmlTextElement*> elements = Elements();
        const size_t at = position.value_or(elements.size());
        if (at > elements.size()) {
            // An element an edit created has no place in the source
            return std::unexpected(XmlTextError{Format("position {} of {} child elements of <{}>", at, elements.size(), _name), std::max(_line, 1u), std::max(_column, 1u)});
        }
        const StringView newline = _document->Newline();
        const String& unit = _document->IndentUnit();

        Optional<String> childIndent;
        if (!elements.empty()) {
            childIndent = elements[at < elements.size() ? at : elements.size() - 1]->Indent();
        } else if (Optional<String> own = Indent(); own) {
            childIndent = std::move(*own) + unit;
        }
        const String base = childIndent.value_or(String{});

        const String text = IndentFragment(fragment, newline, base);
        auto parsed = XmlTextParser(*_document, text).ParseFragment(Depth());
        if (!parsed) {
            return std::unexpected(std::move(parsed.error()));
        }
        XmlTextElement* child = *parsed;
        for (XmlTextElement* created : child->Descendants()) {
            created->_line = 0;
            created->_column = 0;
        }
        if (expand) {
            Expand(*child, base, unit, newline);
        }

        if (_selfClosing) {
            _selfClosing = false;
            _tail.clear();
            _endPad.clear();
            _children.clear();
        }
        child->_parent = this;
        const XmlTextNode node{XmlTextNodeKind::Element, {}, child};
        if (!elements.empty()) {
            if (at < elements.size()) {
                const size_t index = IndexOf(_children, *elements[at]);
                _children.insert(_children.begin() + index, node);
                if (childIndent) {
                    _children.insert(_children.begin() + index + 1, TextNode(newline, *childIndent));
                }
            } else {
                const size_t index = ContentEnd(_children);
                _children.insert(_children.begin() + index, node);
                if (childIndent) {
                    _children.insert(_children.begin() + index, TextNode(newline, *childIndent));
                }
            }
        } else if (!childIndent) {
            _children.clear();
            _children.push_back(node);
        } else {
            _children.erase(_children.begin() + ContentEnd(_children), _children.end());
            _children.push_back(TextNode(newline, *childIndent));
            _children.push_back(node);
            _children.push_back(TextNode(newline, Indent().value_or(String{})));
        }
        return child;
    }

    bool XmlTextElement::RemoveChild(XmlTextElement& child) {
        size_t index = IndexOf(_children, child);
        if (index == _children.size()) {
            return false;
        }
        if (index > 0 && _children[index - 1].IsBlank() && _children[index - 1].text.find('\n') != String::npos) {
            _children.erase(_children.begin() + (index - 1));
            --index;
        }
        _children.erase(_children.begin() + index);
        child._parent = nullptr;
        return true;
    }

    std::expected<Vector<XmlTextElement*>, XmlTextError> XmlTextElement::ReplaceChildren(Span<const String> fragments, bool expand) {
        // Every fragment is read before the first change. Indentation is whitespace between tokens, so what reads here reads in AddChild
        const size_t depth = Depth();
        for (const String& fragment : fragments) {
            const String text = IndentFragment(fragment, _document->Newline(), {});
            if (auto parsed = XmlTextParser(*_document, text).ParseFragment(depth); !parsed) {
                return std::unexpected(std::move(parsed.error()));
            }
        }

        for (XmlTextElement* old : Elements()) {
            old->_parent = nullptr;
        }
        _children.clear();
        Vector<XmlTextElement*> added;
        if (fragments.empty()) {
            _selfClosing = true;
            if (_tail.empty()) {
                _tail = String(kDefaultTailOfOpenedEmpty);
            }
            return added;
        }
        if (_selfClosing) {
            _selfClosing = false;
            _tail.clear();
        }
        added.reserve(fragments.size());
        for (const String& fragment : fragments) {
            auto child = AddChild(fragment, std::nullopt, expand);
            if (!child) {
                return std::unexpected(std::move(child.error()));
            }
            added.push_back(*child);
        }
        return added;
    }

    void XmlTextElement::AppendStartTag(String& out) const {
        out.push_back('<');
        out += _name;
        for (const Attribute& attribute : _attributes) {
            out += attribute.lead;
            out += attribute.name;
            out += attribute.equals;
            out.push_back(attribute.quote);
            out += attribute.raw;
            out.push_back(attribute.quote);
        }
        out += _tail;
        out += _selfClosing ? "/>" : ">";
    }

    void XmlTextElement::AppendEndTag(String& out) const {
        out += "</";
        out += _name;
        out += _endPad;
        out.push_back('>');
    }

    void XmlTextElement::AppendTo(String& out) const {
        struct Open {
            const XmlTextElement* element;
            size_t next;
        };
        AppendStartTag(out);
        if (_selfClosing) {
            return;
        }
        Vector<Open> open{{this, 0}};
        while (!open.empty()) {
            const XmlTextElement& element = *open.back().element;
            if (open.back().next == element._children.size()) {
                element.AppendEndTag(out);
                open.pop_back();
                continue;
            }
            const XmlTextNode& node = element._children[open.back().next++];
            if (node.element == nullptr) {
                out += node.text;
                continue;
            }
            node.element->AppendStartTag(out);
            if (!node.element->_selfClosing) {
                open.push_back({node.element, 0});
            }
        }
    }

    String XmlTextElement::ToText() const {
        String out;
        AppendTo(out);
        return out;
    }

    // =============================================================================
    // XmlTextDocument
    // =============================================================================

    std::expected<UniquePtr<XmlTextDocument>, XmlTextError> XmlTextDocument::Parse(StringView bytes) {
        if (bytes.size() > ReaderLimits::kMaxXmlDocumentBytes) {
            return std::unexpected(XmlTextError{Format("the file is longer than {} bytes", ReaderLimits::kMaxXmlDocumentBytes), 1, 1});
        }
        if (const Optional<uint32_t> line = FindBadUtf8(bytes); line) {
            return std::unexpected(XmlTextError{"the file is not UTF-8", *line, 1});
        }
        auto document = MakeUnique<XmlTextDocument>(PassKey<XmlTextDocument>{});
        if (auto parsed = XmlTextParser(*document, bytes).ParseDocument(); !parsed) {
            return std::unexpected(std::move(parsed.error()));
        }
        if (bytes.find("\r\n") != StringView::npos) {
            document->_newline = "\r\n";
        }
        StringView prolog = document->_prolog;
        if (prolog.starts_with(kByteOrderMark)) {
            prolog.remove_prefix(kByteOrderMark.size());
        }
        if (const Optional<StringView> indent = TrailingIndent(prolog, true); indent) {
            document->_root->_rootIndent = String(*indent);
        }
        document->_indentUnit = document->FindIndentUnit();
        return document;
    }

    XmlTextElement& XmlTextDocument::CreateElement(StringView name) {
        _elements.push_back(MakeUnique<XmlTextElement>(PassKey<XmlTextDocument>{}, *this, name));
        return *_elements.back();
    }

    String XmlTextDocument::FindIndentUnit() const {
        // Document order, with each element's indentation read as it is passed: Indent() searches the siblings, too slow for all of them
        struct Open {
            const XmlTextElement* element;
            size_t next;
            Optional<StringView> indent;
        };
        Vector<Open> open{{_root, 0, _root->_rootIndent ? Optional<StringView>(*_root->_rootIndent) : std::nullopt}};
        while (!open.empty()) {
            Open& top = open.back();
            const Vector<XmlTextNode>& nodes = top.element->_children;
            if (top.next == nodes.size()) {
                open.pop_back();
                continue;
            }
            const size_t index = top.next++;
            const XmlTextElement* child = nodes[index].element;
            if (child == nullptr) {
                continue;
            }
            const Optional<StringView> inner = IndentBefore(top.element->Children(), index);
            if (inner && top.indent && inner->size() > top.indent->size() && inner->starts_with(*top.indent)) {
                return String(inner->substr(top.indent->size()));
            }
            open.push_back({child, 0, inner});
        }
        return String(kDefaultIndentUnit);
    }

    String XmlTextDocument::ToText() const {
        String out = _prolog;
        _root->AppendTo(out);
        out += _epilog;
        return out;
    }

}  // namespace BECore::Migrate
