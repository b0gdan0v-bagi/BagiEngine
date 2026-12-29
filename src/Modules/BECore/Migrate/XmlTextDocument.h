#pragma once

#include <BECore/Reflection/ReaderLimits.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/FunctionRef.h>
#include <BECore/Utils/PassKey.h>
#include <cstddef>
#include <cstdint>
#include <expected>

/// A lossless XML model for the migration of content files: `CLAUDE.md` of this folder
namespace BECore::Migrate {

    [[deprecated("use ReaderLimits::kMaxXmlDocumentBytes")]] inline constexpr size_t kMaxXmlDocumentBytes = ReaderLimits::kMaxXmlDocumentBytes;
    [[deprecated("use ReaderLimits::kMaxXmlNesting")]] inline constexpr size_t kMaxXmlDepth = ReaderLimits::kMaxXmlNesting;

    /// Why a text is refused. Line and column are 1-based, the column counts code points
    struct XmlTextError {
        String message;
        uint32_t line = 1;
        uint32_t column = 1;

        /// `line:column: message`
        [[nodiscard]] String ToString() const;
    };

    /// The raw text of an attribute value written between @p quote marks: `&`, `<`, the quote and every control character are escaped, one that XML
    /// forbids included, so that a value read from a reference is written as one again
    [[nodiscard]] String EscapeXmlAttribute(StringView value, char quote = '"');

    class XmlTextDocument;
    class XmlTextElement;
    class XmlTextParser;

    CORE_ENUM(XmlTextNodeKind, uint8_t, Element, Text, Comment, CData, ProcessingInstruction)

    /// A child of an element
    struct XmlTextNode {
        XmlTextNodeKind kind = XmlTextNodeKind::Text;
        String text;                        ///< The source of every kind but Element, markup included
        XmlTextElement* element = nullptr;  ///< Of an Element; the document owns it

        /// Text of whitespace alone
        [[nodiscard]] bool IsBlank() const;
    };

    /**
     * @brief An element that remembers the source text of each of its parts
     *
     * The document owns it, also after it was removed from its parent. An edit changes only what it names.
     */
    class XmlTextElement {
    public:
        XmlTextElement(PassKey<XmlTextDocument>, XmlTextDocument& document, StringView name);

        XmlTextElement(const XmlTextElement&) = delete;
        XmlTextElement& operator=(const XmlTextElement&) = delete;

        [[nodiscard]] const String& Name() const {
            return _name;
        }
        [[nodiscard]] XmlTextElement* Parent() const {
            return _parent;
        }
        /// Of the start tag in the parsed source; 0 for an element an edit created
        [[nodiscard]] uint32_t Line() const {
            return _line;
        }
        [[nodiscard]] uint32_t Column() const {
            return _column;
        }
        [[nodiscard]] bool IsSelfClosing() const {
            return _selfClosing;
        }
        /// The whitespace between the last attribute (or the name) and the closing bracket of the start tag
        [[nodiscard]] const String& Tail() const {
            return _tail;
        }

        /// Invalidated by an edit of the children
        [[nodiscard]] Span<const XmlTextNode> Children() const;
        [[nodiscard]] Vector<XmlTextElement*> Elements() const;
        /// The first child element of that name, or nullptr
        [[nodiscard]] XmlTextElement* Child(StringView name) const;
        /// This element and every descendant in document order; a snapshot, so the tree may be edited while it is walked
        [[nodiscard]] Vector<XmlTextElement*> Descendants();
        [[nodiscard]] Vector<XmlTextElement*> FindAll(FunctionRef<bool(const XmlTextElement&)> predicate);

        [[nodiscard]] bool Has(StringView name) const;
        /// The value a parser reads: line breaks and tabs become spaces, then the entities are resolved; one it does not know stays
        [[nodiscard]] Optional<String> Get(StringView name) const;
        /// The value as it stands in the source
        [[nodiscard]] Optional<String> GetRaw(StringView name) const;
        /// In source order
        [[nodiscard]] Vector<String> AttributeNames() const;
        /// (name, decoded value) of every attribute, in source order
        [[nodiscard]] Vector<Pair<String, String>> Items() const;

        /// The whitespace between the start of the line and the start tag; none when something else stands before it there
        [[nodiscard]] Optional<String> Indent() const;

        /**
         * @brief Sets an attribute, escaping what it writes
         *
         * An existing one keeps its place and its quotes, and its raw text when the decoded value is already @p value. A new one
         * goes last: after a space, or on a line of its own with the indentation of the others when the start tag spans lines.
         */
        void Set(StringView name, StringView value);
        /**
         * @brief Writes the source text of the value of an existing attribute, for an edit that keeps the references around it
         *
         * False when there is no such attribute or @p raw holds its quote or a `<`.
         */
        bool SetRaw(StringView name, StringView raw);
        /// Removes an attribute with the whitespace before it; false when there was none
        bool Remove(StringView name);
        /// Gives an attribute another name in its place; false when there is none of @p name or one of @p to already
        bool RenameAttribute(StringView name, StringView to);
        void Rename(StringView name);

        /**
         * @brief Inserts the element written in @p fragment (the whitespace around it is dropped) as child element number
         * @p position, or after the last node that is not blank
         *
         * The child takes the indentation of its siblings, or one level deeper than this element, and the line ending of the
         * file; a self-closing element is opened. The first line of a multi-line fragment has no indentation of its own. With
         * @p expand an element of the fragment whose children have nothing between them is laid out one child per line. An
         * element that stands inline and has no child elements loses its text and comments.
         *
         * @return The new element, or why nothing changed: a bad fragment (positions are in the indented fragment), a position
         * past the child elements, a result deeper than ReaderLimits::kMaxXmlNesting
         */
        std::expected<XmlTextElement*, XmlTextError> AddChild(StringView fragment, Optional<size_t> position = std::nullopt, bool expand = true);
        /// Removes a child element with the whitespace line before it; false when @p child is no child of this element
        bool RemoveChild(XmlTextElement& child);
        /**
         * @brief Replaces all content (elements, comments, text) by the elements written in @p fragments, laid out as AddChild does
         *
         * No fragments leave a self-closing element. A refusal of one fragment changes nothing.
         */
        std::expected<Vector<XmlTextElement*>, XmlTextError> ReplaceChildren(Span<const String> fragments, bool expand = true);

        void AppendTo(String& out) const;
        [[nodiscard]] String ToText() const;

    private:
        friend class XmlTextDocument;
        friend class XmlTextParser;

        struct Attribute {
            String lead;  ///< The whitespace before the name
            String name;
            String equals;  ///< From the end of the name to the opening quote: `=` with the whitespace around it
            String raw;     ///< The value as written, without the quotes
            char quote = '"';
        };

        static void Expand(XmlTextElement& element, const String& indent, StringView unit, StringView newline);

        [[nodiscard]] const Attribute* FindAttribute(StringView name) const;
        [[nodiscard]] Attribute* FindAttribute(StringView name);
        /// Elements from the root to this one, both included
        [[nodiscard]] size_t Depth() const;
        void AppendStartTag(String& out) const;
        void AppendEndTag(String& out) const;

        XmlTextDocument* _document = nullptr;
        XmlTextElement* _parent = nullptr;
        String _name;
        Vector<Attribute> _attributes;
        String _tail;
        String _endPad;  ///< The whitespace inside the end tag after the name
        Vector<XmlTextNode> _children;
        /// Of the root alone, which has no sibling before it to read the indentation from
        Optional<String> _rootIndent;
        uint32_t _line = 0;
        uint32_t _column = 0;
        bool _selfClosing = false;
    };

    /**
     * @brief A parsed file: the raw text before the root element, the root and the raw text after it
     *
     * Unchanged, it writes the bytes it read. It does not check names against the XML grammar beyond what finding the tags needs,
     * expands no entity and reads no DTD (a DOCTYPE stays in the prolog). Elements live flat in the document, so no operation on
     * a deep tree recurses.
     */
    class XmlTextDocument {
    public:
        /// UTF-8 text of at most ReaderLimits::kMaxXmlDocumentBytes, or why it is refused
        [[nodiscard]] static std::expected<UniquePtr<XmlTextDocument>, XmlTextError> Parse(StringView bytes);

        explicit XmlTextDocument(PassKey<XmlTextDocument>) {}

        XmlTextDocument(const XmlTextDocument&) = delete;
        XmlTextDocument& operator=(const XmlTextDocument&) = delete;

        [[nodiscard]] XmlTextElement& Root() const {
            return *_root;
        }
        [[nodiscard]] const String& Prolog() const {
            return _prolog;
        }
        [[nodiscard]] const String& Epilog() const {
            return _epilog;
        }
        /// `\r\n` when the source holds one anywhere, else `\n`
        [[nodiscard]] StringView Newline() const {
            return _newline;
        }
        /// The indentation step of the source: its first element that stands on a line one level inside its parent's; two spaces when
        /// it shows none
        [[nodiscard]] const String& IndentUnit() const {
            return _indentUnit;
        }

        [[nodiscard]] String ToText() const;

    private:
        friend class XmlTextElement;
        friend class XmlTextParser;

        XmlTextElement& CreateElement(StringView name);
        [[nodiscard]] String FindIndentUnit() const;

        Vector<UniquePtr<XmlTextElement>> _elements;
        XmlTextElement* _root = nullptr;
        String _prolog;
        String _epilog;
        String _indentUnit;
        StringView _newline = "\n";  ///< Views a literal
    };

}  // namespace BECore::Migrate
