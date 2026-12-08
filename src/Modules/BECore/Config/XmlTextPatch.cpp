#include "XmlTextPatch.h"

#include <EASTL/sort.h>

namespace BECore {

    namespace {

        constexpr unsigned kParseFlags = pugi::parse_default | pugi::parse_comments | pugi::parse_declaration | pugi::parse_pi;

        constexpr StringView kNameStopCharacters = "=<>/\"'&";
        constexpr StringView kNameExtraCharacters = "-.";
        constexpr StringView kCommentOpen = "<!--";
        constexpr StringView kCommentClose = "-->";
        constexpr StringView kUtf8ByteOrderMark = "\xEF\xBB\xBF";

        bool IsBlank(char c) {
            return c == ' ' || c == '\t';
        }

        bool IsXmlSpace(char c) {
            return IsBlank(c) || c == '\r' || c == '\n';
        }

        bool IsLineBreak(char c) {
            return c == '\r' || c == '\n';
        }

        /// FF FE and FE FF: the byte order marks of UTF-16 (and the first two bytes of UTF-32's)
        bool IsUtf16ByteOrderMark(unsigned char first, unsigned char second) {
            constexpr unsigned char kMarkHigh = 0xFF;
            constexpr unsigned char kMarkLow = 0xFE;
            return (first == kMarkHigh && second == kMarkLow) || (first == kMarkLow && second == kMarkHigh);
        }

        bool IsHighByte(char c) {
            return (static_cast<unsigned char>(c) & 0x80U) != 0;
        }

        bool IsNameStart(char c) {
            return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_' || c == ':' || IsHighByte(c);
        }

        bool IsNameCharacter(char c) {
            return IsNameStart(c) || (c >= '0' && c <= '9') || kNameExtraCharacters.find(c) != StringView::npos;
        }

        bool IsValidName(StringView name) {
            if (name.empty() || !IsNameStart(name.front())) {
                return false;
            }
            for (const char c : name) {
                if (!IsNameCharacter(c)) {
                    return false;
                }
            }
            return true;
        }

        /// One attribute of a start tag as written in the text; every offset is a byte offset into the text
        struct ScannedAttribute {
            /// End of the token before the attribute (the element's name or the previous closing quote)
            size_t gapBegin = 0;
            size_t nameBegin = 0;
            size_t nameEnd = 0;
            /// First byte after the opening quote
            size_t valueBegin = 0;
            /// The closing quote
            size_t valueEnd = 0;
            char quote = '"';
        };

        struct ScannedTag {
            size_t nameEnd = 0;
            /// The '>' that ends the tag, or the '/' of a "/>"
            size_t close = 0;
            bool selfClosing = false;
            Vector<ScannedAttribute> attributes;
        };

        struct Replacement {
            size_t begin = 0;
            size_t end = 0;
            String text;
        };

        size_t SkipSpace(StringView text, size_t pos) {
            while (pos < text.size() && IsXmlSpace(text[pos])) {
                ++pos;
            }
            return pos;
        }

        bool ScanStartTag(StringView text, size_t nameBegin, size_t nameLength, ScannedTag& tag, String& error) {
            size_t pos = nameBegin + nameLength;
            tag.nameEnd = pos;
            tag.attributes.clear();
            size_t gapBegin = pos;
            while (true) {
                const size_t tokenBegin = SkipSpace(text, pos);
                if (tokenBegin >= text.size()) {
                    error = "the start tag does not end";
                    return false;
                }
                const char c = text[tokenBegin];
                tag.close = tokenBegin;
                tag.selfClosing = c == '/';
                if (c == '>') {
                    return true;
                }
                if (c == '/') {
                    if (tokenBegin + 1 < text.size() && text[tokenBegin + 1] == '>') {
                        return true;
                    }
                    error = "a '/' in the start tag is not followed by '>'";
                    return false;
                }
                if (tokenBegin == pos) {
                    error = "an attribute does not follow whitespace";
                    return false;
                }

                ScannedAttribute attribute;
                attribute.gapBegin = gapBegin;
                attribute.nameBegin = tokenBegin;
                pos = tokenBegin;
                while (pos < text.size() && !IsXmlSpace(text[pos]) && kNameStopCharacters.find(text[pos]) == StringView::npos) {
                    ++pos;
                }
                attribute.nameEnd = pos;
                if (attribute.nameEnd == attribute.nameBegin) {
                    error = "an attribute has no name";
                    return false;
                }
                pos = SkipSpace(text, pos);
                if (pos >= text.size() || text[pos] != '=') {
                    error = "an attribute has no '='";
                    return false;
                }
                pos = SkipSpace(text, pos + 1);
                if (pos >= text.size() || (text[pos] != '"' && text[pos] != '\'')) {
                    error = "an attribute value is not quoted";
                    return false;
                }
                attribute.quote = text[pos];
                attribute.valueBegin = pos + 1;
                const size_t closing = text.find(attribute.quote, attribute.valueBegin);
                if (closing == StringView::npos) {
                    error = "an attribute value does not end";
                    return false;
                }
                attribute.valueEnd = closing;
                pos = closing + 1;
                gapBegin = pos;
                tag.attributes.push_back(attribute);
            }
        }

        /// Whether the start tag at @p offset is the one the document read for @p element
        bool MatchesDocument(StringView text, pugi::xml_node element, ScannedTag& tag, ptrdiff_t offset, String& error) {
            constexpr StringView kMismatch = "the text does not match the document: ";
            const StringView name = element.name();
            if (offset < 1 || static_cast<size_t>(offset) + name.size() > text.size()) {
                error = Format("{}the element '{}' is outside the text", kMismatch, name);
                return false;
            }
            const size_t nameBegin = static_cast<size_t>(offset);
            if (text[nameBegin - 1] != '<' || text.substr(nameBegin, name.size()) != name) {
                error = Format("{}no '<{}' at byte {}", kMismatch, name, nameBegin - 1);
                return false;
            }
            const size_t afterName = nameBegin + name.size();
            if (afterName >= text.size() || !(IsXmlSpace(text[afterName]) || text[afterName] == '/' || text[afterName] == '>')) {
                error = Format("{}the tag at byte {} is not '<{}'", kMismatch, nameBegin - 1, name);
                return false;
            }
            String scanError;
            if (!ScanStartTag(text, nameBegin, name.size(), tag, scanError)) {
                error = Format("{}'<{}': {}", kMismatch, name, scanError);
                return false;
            }
            size_t index = 0;
            for (const pugi::xml_attribute attribute : element.attributes()) {
                const StringView attributeName = attribute.name();
                const bool same = index < tag.attributes.size() && text.substr(tag.attributes[index].nameBegin, tag.attributes[index].nameEnd - tag.attributes[index].nameBegin) == attributeName;
                if (!same) {
                    error = Format("{}the attributes of '<{}>' differ at '{}'", kMismatch, name, attributeName);
                    return false;
                }
                ++index;
            }
            if (index != tag.attributes.size()) {
                error = Format("{}'<{}>' has more attributes in the text", kMismatch, name);
                return false;
            }
            return true;
        }

        void AppendCharacterReference(String& out, char c) {
            out.append(Format("&#{};", static_cast<int>(c)));
        }

        /// A value as it is written between @p quote characters; a control character that XML 1.0 forbids is refused
        bool AppendEscaped(String& out, StringView value, char quote, String& error) {
            for (const char c : value) {
                switch (c) {
                    case '&':
                        out.append("&amp;");
                        break;
                    case '<':
                        out.append("&lt;");
                        break;
                    case '\n':
                    case '\r':
                    case '\t':
                        AppendCharacterReference(out, c);
                        break;
                    default:
                        if (c == quote) {
                            out.append(quote == '"' ? "&quot;" : "&apos;");
                        } else if (static_cast<unsigned char>(c) < 0x20U) {
                            error = Format("a value holds the control character {}", static_cast<int>(c));
                            return false;
                        } else {
                            out.push_back(c);
                        }
                        break;
                }
            }
            return true;
        }

        const ScannedAttribute* FindScanned(StringView text, const ScannedTag& tag, StringView name) {
            for (const ScannedAttribute& attribute : tag.attributes) {
                if (text.substr(attribute.nameBegin, attribute.nameEnd - attribute.nameBegin) == name) {
                    return &attribute;
                }
            }
            return nullptr;
        }

        /// What goes between the last token and a new attribute: the line break and indentation of the last attribute
        /// when that one starts a line, a single space otherwise
        String AddSeparator(StringView text, const ScannedTag& tag) {
            if (tag.attributes.empty()) {
                return " ";
            }
            const ScannedAttribute& last = tag.attributes.back();
            const StringView gap = text.substr(last.gapBegin, last.nameBegin - last.gapBegin);
            for (size_t i = 0; i < gap.size(); ++i) {
                if (IsLineBreak(gap[i])) {
                    return String{gap.substr(i)};
                }
            }
            return " ";
        }

        bool BuildReplacements(StringView text, const XmlTextPatch::ElementEdit& edit, const ScannedTag& tag, Vector<Replacement>& replacements, String& error) {
            String added;
            const String separator = AddSeparator(text, tag);
            for (const XmlTextPatch::AttributeEdit& attributeEdit : edit.attributes) {
                const ScannedAttribute* scanned = FindScanned(text, tag, attributeEdit.name);
                if (!attributeEdit.value) {
                    if (scanned != nullptr) {
                        replacements.push_back({scanned->gapBegin, scanned->valueEnd + 1, String{}});
                    }
                    continue;
                }
                if (scanned != nullptr) {
                    Replacement replacement{scanned->valueBegin, scanned->valueEnd, String{}};
                    if (!AppendEscaped(replacement.text, *attributeEdit.value, scanned->quote, error)) {
                        return false;
                    }
                    replacements.push_back(eastl::move(replacement));
                    continue;
                }
                added.append(separator);
                added.append(attributeEdit.name);
                added.append("=\"");
                if (!AppendEscaped(added, *attributeEdit.value, '"', error)) {
                    return false;
                }
                added.push_back('"');
            }
            if (!added.empty()) {
                const size_t insertAt = tag.attributes.empty() ? tag.nameEnd : tag.attributes.back().valueEnd + 1;
                replacements.push_back({insertAt, insertAt, eastl::move(added)});
            }
            return true;
        }

        /// An element as written in the text: from its '<' to the byte after its end tag or "/>"
        struct LocatedElement {
            size_t begin = 0;
            size_t end = 0;
            ScannedTag tag;
        };

        bool SkipPast(StringView text, size_t& pos, StringView terminator) {
            const size_t found = text.find(terminator, pos);
            if (found == StringView::npos) {
                return false;
            }
            pos = found + terminator.size();
            return true;
        }

        /// The byte after the end tag of the element whose start tag ends before @p pos
        bool FindElementEnd(StringView text, size_t pos, size_t& end, String& error) {
            ScannedTag tag;
            size_t depth = 1;
            while ((pos = text.find('<', pos)) != StringView::npos) {
                const StringView rest = text.substr(pos);
                if (rest.starts_with(kCommentOpen)) {
                    if (!SkipPast(text, pos, kCommentClose)) {
                        break;
                    }
                } else if (rest.starts_with("<![CDATA[")) {
                    if (!SkipPast(text, pos, "]]>")) {
                        break;
                    }
                } else if (rest.starts_with("<?")) {
                    if (!SkipPast(text, pos, "?>")) {
                        break;
                    }
                } else if (rest.starts_with("</")) {
                    if (!SkipPast(text, pos, ">")) {
                        break;
                    }
                    if (--depth == 0) {
                        end = pos;
                        return true;
                    }
                } else {
                    size_t nameEnd = pos + 1;
                    while (nameEnd < text.size() && !IsXmlSpace(text[nameEnd]) && text[nameEnd] != '/' && text[nameEnd] != '>') {
                        ++nameEnd;
                    }
                    if (!ScanStartTag(text, pos + 1, nameEnd - pos - 1, tag, error)) {
                        return false;
                    }
                    if (!tag.selfClosing) {
                        ++depth;
                    }
                    pos = tag.close + 1;
                }
            }
            error = "an element does not end";
            return false;
        }

        bool LocateElement(StringView text, pugi::xml_node element, LocatedElement& located, String& error) {
            if (element.type() != pugi::node_element) {
                error = "a change names a node that is not an element";
                return false;
            }
            const ptrdiff_t offset = element.offset_debug();
            if (!MatchesDocument(text, element, located.tag, offset, error)) {
                return false;
            }
            located.begin = static_cast<size_t>(offset) - 1;
            if (located.tag.selfClosing) {
                located.end = located.tag.close + 2;
                return true;
            }
            return FindElementEnd(text, located.tag.close + 1, located.end, error);
        }

        size_t SkipBlanks(StringView text, size_t pos) {
            while (pos < text.size() && IsBlank(text[pos])) {
                ++pos;
            }
            return pos;
        }

        size_t SkipBlanksAndComments(StringView text, size_t pos) {
            while (true) {
                pos = SkipBlanks(text, pos);
                size_t after = pos;
                if (!text.substr(pos).starts_with(kCommentOpen) || !SkipPast(text, after, kCommentClose)) {
                    return pos;
                }
                pos = after;
            }
        }

        /// Where the line of @p pos starts; a byte order mark is before the first line, not part of it
        size_t LineStart(StringView text, size_t pos) {
            const size_t first = text.starts_with(kUtf8ByteOrderMark) ? kUtf8ByteOrderMark.size() : 0;
            while (pos > first && !IsLineBreak(text[pos - 1])) {
                --pos;
            }
            return pos;
        }

        /// Whether nothing but blanks is before @p pos on its line
        bool StartsLine(StringView text, size_t pos) {
            return SkipBlanks(text, LineStart(text, pos)) >= pos;
        }

        /// Whether the byte at @p pos, past the blanks, ends a line
        bool IsLineEnd(StringView text, size_t pos) {
            return pos < text.size() && IsLineBreak(text[pos]);
        }

        /// The byte after the LF, CRLF or CR at @p pos; @p pos at the end of the text
        size_t LineBreakEnd(StringView text, size_t pos) {
            if (pos >= text.size()) {
                return pos;
            }
            return text.substr(pos).starts_with("\r\n") ? pos + 2 : pos + 1;
        }

        StringView FirstLineBreak(StringView text) {
            const size_t pos = text.find_first_of("\r\n");
            return pos == StringView::npos ? StringView{"\n"} : text.substr(pos, LineBreakEnd(text, pos) - pos);
        }

        /// The indentation of @p element when it starts its line
        Optional<StringView> IndentOf(StringView text, pugi::xml_node element) {
            const ptrdiff_t offset = element.offset_debug();
            if (element.type() != pugi::node_element || offset < 1 || static_cast<size_t>(offset) > text.size()) {
                return std::nullopt;
            }
            const size_t open = static_cast<size_t>(offset) - 1;
            if (!StartsLine(text, open)) {
                return std::nullopt;
            }
            const size_t lineStart = LineStart(text, open);
            return text.substr(lineStart, open - lineStart);
        }

        pugi::xml_node FirstElementChild(pugi::xml_node element) {
            for (const pugi::xml_node child : element.children()) {
                if (child.type() == pugi::node_element) {
                    return child;
                }
            }
            return {};
        }

        /// How a child of @p parent is indented: like its first child, else like the children of an element of the same name
        /// next to it, else one step of the file deeper than @p parent
        String ChildIndent(StringView text, pugi::xml_node parent, StringView parentIndent) {
            if (const auto indent = IndentOf(text, FirstElementChild(parent))) {
                return String{*indent};
            }
            for (const pugi::xml_node sibling : parent.parent().children(parent.name())) {
                if (const auto indent = IndentOf(text, FirstElementChild(sibling))) {
                    return String{*indent};
                }
            }
            const StringView outer = IndentOf(text, parent.parent()).value_or(StringView{});
            String indent{parentIndent};
            if (parentIndent.size() > outer.size() && parentIndent.starts_with(outer)) {
                indent.append(parentIndent.data() + outer.size(), parentIndent.size() - outer.size());
            } else {
                indent.append("  ");
            }
            return indent;
        }

        bool BuildMarkup(const XmlTextPatch::NewElement& element, bool spaceBeforeSlash, String& markup, String& error) {
            if (!IsValidName(element.name)) {
                error = Format("'{}' is not an element name", element.name);
                return false;
            }
            markup = Format("<{}", element.name);
            for (size_t i = 0; i < element.attributes.size(); ++i) {
                const XmlTextPatch::Attribute& attribute = element.attributes[i];
                if (!IsValidName(attribute.name)) {
                    error = Format("'{}' is not an attribute name", attribute.name);
                    return false;
                }
                for (size_t j = 0; j < i; ++j) {
                    if (element.attributes[j].name == attribute.name) {
                        error = Format("the attribute '{}' of a new '<{}>' is set twice", attribute.name, element.name);
                        return false;
                    }
                }
                markup.push_back(' ');
                markup.append(attribute.name);
                markup.append("=\"");
                if (!AppendEscaped(markup, attribute.value, '"', error)) {
                    return false;
                }
                markup.push_back('"');
            }
            markup.append(spaceBeforeSlash ? " />" : "/>");
            return true;
        }

        /// Each of @p markup between @p before and @p after
        String Join(const Vector<String>& markup, StringView before, StringView after) {
            String joined;
            for (const String& element : markup) {
                joined.append(before.data(), before.size());
                joined.append(element);
                joined.append(after.data(), after.size());
            }
            return joined;
        }

        Replacement InsertAfter(StringView text, const LocatedElement& after, const Vector<String>& markup) {
            if (!StartsLine(text, after.begin)) {
                return {after.end, after.end, Join(markup, {}, {})};
            }
            const size_t lineStart = LineStart(text, after.begin);
            const StringView indent = text.substr(lineStart, after.begin - lineStart);
            const size_t rest = SkipBlanksAndComments(text, after.end);
            if (IsLineEnd(text, rest)) {
                const size_t next = LineBreakEnd(text, rest);
                return {next, next, Join(markup, indent, text.substr(rest, next - rest))};
            }
            String before{FirstLineBreak(text)};
            before.append(indent.data(), indent.size());
            return {after.end, after.end, Join(markup, before, {})};
        }

        Replacement InsertFirst(StringView text, pugi::xml_node parent, const LocatedElement& located, const Vector<String>& markup) {
            const ScannedTag& tag = located.tag;
            const bool ownLine = StartsLine(text, located.begin);
            const size_t lineStart = LineStart(text, located.begin);
            const StringView parentIndent = ownLine ? text.substr(lineStart, located.begin - lineStart) : StringView{};
            const StringView lineBreak = FirstLineBreak(text);
            String before{lineBreak};
            before.append(ChildIndent(text, parent, parentIndent));
            String closingLine{lineBreak};
            closingLine.append(parentIndent.data(), parentIndent.size());

            if (tag.selfClosing) {
                const size_t from = tag.attributes.empty() ? tag.nameEnd : tag.attributes.back().valueEnd + 1;
                String block = ">";
                block.append(ownLine ? Join(markup, before, {}) : Join(markup, {}, {}));
                if (ownLine) {
                    block.append(closingLine);
                }
                block.append(Format("</{}>", parent.name()));
                return {from, located.end, eastl::move(block)};
            }

            const size_t content = tag.close + 1;
            const size_t rest = SkipBlanksAndComments(text, content);
            if (IsLineEnd(text, rest)) {
                const size_t next = LineBreakEnd(text, rest);
                return {next, next, Join(markup, StringView{before}.substr(lineBreak.size()), text.substr(rest, next - rest))};
            }
            if (ownLine && text.substr(content).starts_with("</")) {
                String block = Join(markup, before, {});
                block.append(closingLine);
                return {content, content, eastl::move(block)};
            }
            return {content, content, Join(markup, {}, {})};
        }

        bool BuildInsertion(StringView text, const XmlTextPatch::Insertion& insertion, Vector<Replacement>& replacements, String& error) {
            LocatedElement parent;
            if (!LocateElement(text, insertion.parent, parent, error)) {
                return false;
            }
            if (insertion.after && insertion.after.parent() != insertion.parent) {
                error = Format("the element to insert after is not a child of '<{}>'", insertion.parent.name());
                return false;
            }
            const pugi::xml_node neighbourNode = insertion.after ? insertion.after : FirstElementChild(insertion.parent);
            LocatedElement neighbour;
            if (neighbourNode && !LocateElement(text, neighbourNode, neighbour, error)) {
                return false;
            }
            const bool spaceBeforeSlash = neighbourNode && neighbour.tag.selfClosing && text[neighbour.tag.close - 1] == ' ';
            Vector<String> markup;
            for (const XmlTextPatch::NewElement& element : insertion.elements) {
                if (!BuildMarkup(element, spaceBeforeSlash, markup.emplace_back(), error)) {
                    return false;
                }
            }
            if (!markup.empty()) {
                replacements.push_back(insertion.after ? InsertAfter(text, neighbour, markup) : InsertFirst(text, insertion.parent, parent, markup));
            }
            return true;
        }

        /// The bytes that go with the removed [begin, end): its whole line when nothing else is on it, else the blanks beside it
        Replacement RemovalOf(StringView text, size_t begin, size_t end) {
            const size_t rest = SkipBlanks(text, end);
            if (rest < text.size() && !IsLineBreak(text[rest])) {
                return {begin, rest, String{}};
            }
            if (StartsLine(text, begin)) {
                return {LineStart(text, begin), LineBreakEnd(text, rest), String{}};
            }
            while (begin > 0 && IsBlank(text[begin - 1])) {
                --begin;
            }
            return {begin, rest, String{}};
        }

        bool BuildRemovals(StringView text, Span<const pugi::xml_node> removals, Vector<Replacement>& replacements, String& error) {
            Vector<Replacement> elements;
            LocatedElement located;
            for (const pugi::xml_node element : removals) {
                if (!LocateElement(text, element, located, error)) {
                    return false;
                }
                elements.push_back({located.begin, located.end, String{}});
            }
            eastl::sort(elements.begin(), elements.end(), [](const Replacement& a, const Replacement& b) { return a.begin < b.begin; });
            for (size_t i = 0; i < elements.size();) {
                const size_t begin = elements[i].begin;
                size_t end = elements[i].end;
                // Neighbours with only blanks between them go as one piece, so that their line goes too
                for (++i; i < elements.size(); ++i) {
                    if (elements[i].begin < end) {
                        error = "an element is removed twice, or together with an element that holds it";
                        return false;
                    }
                    if (SkipBlanks(text, end) != elements[i].begin) {
                        break;
                    }
                    end = elements[i].end;
                }
                replacements.push_back(RemovalOf(text, begin, end));
            }
            return true;
        }

        bool CheckInsertionPlaces(Span<const pugi::xml_node> removals, Span<const XmlTextPatch::Insertion> insertions, String& error) {
            for (size_t i = 0; i < insertions.size(); ++i) {
                const XmlTextPatch::Insertion& insertion = insertions[i];
                for (const pugi::xml_node removed : removals) {
                    if (removed == insertion.parent || removed == insertion.after) {
                        error = Format("'<{}>' is removed and an insertion is placed by it", removed.name());
                        return false;
                    }
                }
                for (size_t j = 0; j < i; ++j) {
                    if (insertions[j].parent == insertion.parent && insertions[j].after == insertion.after) {
                        error = Format("two insertions go to the same place of '<{}>'", insertion.parent.name());
                        return false;
                    }
                }
            }
            return true;
        }

        bool CheckAttributeEdits(const XmlTextPatch::ElementEdit& edit, String& error) {
            for (size_t i = 0; i < edit.attributes.size(); ++i) {
                const String& name = edit.attributes[i].name;
                if (!IsValidName(name)) {
                    error = Format("'{}' is not an attribute name", name);
                    return false;
                }
                for (size_t j = 0; j < i; ++j) {
                    if (edit.attributes[j].name == name) {
                        error = Format("the attribute '{}' of '<{}>' is edited twice", name, edit.element.name());
                        return false;
                    }
                }
            }
            return true;
        }

    }  // namespace

    bool XmlTextPatch::Parse(StringView text, pugi::xml_document& doc, String& error) {
        if (text.size() >= 2 && IsUtf16ByteOrderMark(static_cast<unsigned char>(text[0]), static_cast<unsigned char>(text[1]))) {
            error = "the text is UTF-16 or UTF-32, only UTF-8 is patched";
            return false;
        }
        if (text.find('\0') != StringView::npos) {
            error = "the text holds a NUL byte";
            return false;
        }
        doc.reset();
        const pugi::xml_parse_result result = doc.load_buffer(text.data(), text.size(), kParseFlags, pugi::encoding_utf8);
        if (!result) {
            error = Format("the text does not parse: {} at byte {}", result.description(), result.offset);
            return false;
        }
        return true;
    }

    bool XmlTextPatch::Apply(StringView text, Span<const ElementEdit> edits, String& out, String& error) {
        return Apply(text, edits, {}, {}, out, error);
    }

    bool XmlTextPatch::Apply(StringView text, Span<const ElementEdit> edits, Span<const pugi::xml_node> removals, Span<const Insertion> insertions, String& out, String& error) {
        if (!CheckInsertionPlaces(removals, insertions, error)) {
            return false;
        }
        Vector<Replacement> replacements;
        Vector<ptrdiff_t> offsets;
        ScannedTag tag;
        for (const ElementEdit& edit : edits) {
            if (edit.element.type() != pugi::node_element) {
                error = "an edit names a node that is not an element";
                return false;
            }
            if (!CheckAttributeEdits(edit, error)) {
                return false;
            }
            const ptrdiff_t offset = edit.element.offset_debug();
            for (const ptrdiff_t seen : offsets) {
                if (seen == offset) {
                    error = Format("the element '<{}>' at byte {} is edited twice", edit.element.name(), offset);
                    return false;
                }
            }
            offsets.push_back(offset);
            if (!MatchesDocument(text, edit.element, tag, offset, error)) {
                return false;
            }
            if (!BuildReplacements(text, edit, tag, replacements, error)) {
                return false;
            }
        }

        if (!BuildRemovals(text, removals, replacements, error)) {
            return false;
        }
        for (const Insertion& insertion : insertions) {
            if (!BuildInsertion(text, insertion, replacements, error)) {
                return false;
            }
        }

        eastl::sort(replacements.begin(), replacements.end(), [](const Replacement& a, const Replacement& b) { return a.begin != b.begin ? a.begin < b.begin : a.end < b.end; });
        String result;
        result.reserve(text.size());
        size_t copied = 0;
        for (const Replacement& replacement : replacements) {
            if (replacement.begin < copied) {
                error = "two edits touch the same bytes";
                return false;
            }
            result.append(text.data() + copied, replacement.begin - copied);
            result.append(replacement.text);
            copied = replacement.end;
        }
        result.append(text.data() + copied, text.size() - copied);
        out = eastl::move(result);
        return true;
    }

}  // namespace BECore
