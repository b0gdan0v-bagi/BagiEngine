#pragma once

#include <BECore/Config/XmlLineIndex.h>
#include <BECore/File/Path.h>
#include <BECore/Memory/ArenaAllocator.h>
#include <BECore/Memory/LinearArena.h>
#include <BECore/Reflection/IDeserializer.h>
#include <pugixml.hpp>

namespace BECore {

    class XmlNode;

    /**
     * @brief XML reader over pugixml.
     *
     * A name is read from the first attribute or element that has it, and a text between the elements, a second root and the like are
     * passed over. SetStrictLayout(true) makes each of them an error with a line (.claude/rules/reflection-module.md, "Serialization").
     *
     * @example
     * XmlDeserializer deserializer;
     * deserializer.LoadFromFile("save.xml");
     * deserializer.BeginObject("player");
     * int32_t health;
     * deserializer.ReadAttribute("health", health);
     * deserializer.EndObject();
     *
     * if (deserializer.HasErrors()) {
     *     LogDeserializeErrors("save.xml", deserializer);  // Reflection/OpenDeserializer.h
     * }
     */
    class XmlDeserializer : public IDeserializer {
    public:
        XmlDeserializer();
        ~XmlDeserializer() override = default;

        XmlDeserializer(const XmlDeserializer&) = delete;
        XmlDeserializer& operator=(const XmlDeserializer&) = delete;
        XmlDeserializer(XmlDeserializer&&) = default;
        XmlDeserializer& operator=(XmlDeserializer&&) = default;

        /**
         * @brief Load XML from file
         *
         * Refused with an error, before the file is read, when the path is not a regular file or the file is over
         * ReaderLimits::kMaxXmlDocumentBytes. Any load drops the earlier document: after a refusal nothing is readable.
         */
        bool LoadFromFile(const Path& path);

        /**
         * @brief Load XML from a virtual path (CoreManager::GetFileSystem()), as LoadFromFile.
         */
        bool LoadFromVirtualPath(StringView virtualPath);

        /**
         * @brief Load XML from string
         *
         * The text is UTF-8 whatever its first bytes are, and at most ReaderLimits::kMaxXmlDocumentBytes. Any load drops the earlier
         * document: after a refusal nothing is readable.
         */
        bool LoadFromString(StringView xmlContent);

        /**
         * @brief Read from a node without copying it: the document that owns the node must outlive the reads.
         *
         * @p lines is the index of the text that document was parsed from, borrowed as long as the node is; errors under strict layout get
         * their lines from it, and none without it.
         */
        bool LoadFromXmlNode(const XmlNode& node, const XmlLineIndex* lines = nullptr);

        [[deprecated("use ReadAttribute")]] bool Read(StringView name, bool& outValue) override;
        [[deprecated("use ReadAttribute")]] bool Read(StringView name, int8_t& outValue) override;
        [[deprecated("use ReadAttribute")]] bool Read(StringView name, uint8_t& outValue) override;
        [[deprecated("use ReadAttribute")]] bool Read(StringView name, int16_t& outValue) override;
        [[deprecated("use ReadAttribute")]] bool Read(StringView name, uint16_t& outValue) override;
        [[deprecated("use ReadAttribute")]] bool Read(StringView name, int32_t& outValue) override;
        [[deprecated("use ReadAttribute")]] bool Read(StringView name, uint32_t& outValue) override;
        [[deprecated("use ReadAttribute")]] bool Read(StringView name, int64_t& outValue) override;
        [[deprecated("use ReadAttribute")]] bool Read(StringView name, uint64_t& outValue) override;
        [[deprecated("use ReadAttribute")]] bool Read(StringView name, float& outValue) override;
        [[deprecated("use ReadAttribute")]] bool Read(StringView name, double& outValue) override;
        [[deprecated("use ReadAttribute")]] bool Read(StringView name, String& outValue) override;
        [[deprecated("use ReadAttribute")]] bool Read(StringView name, PoolString& outValue) override;

        bool ReadAttribute(StringView name, bool& outValue) override;
        bool ReadAttribute(StringView name, int8_t& outValue) override;
        bool ReadAttribute(StringView name, uint8_t& outValue) override;
        bool ReadAttribute(StringView name, int16_t& outValue) override;
        bool ReadAttribute(StringView name, uint16_t& outValue) override;
        bool ReadAttribute(StringView name, int32_t& outValue) override;
        bool ReadAttribute(StringView name, uint32_t& outValue) override;
        bool ReadAttribute(StringView name, int64_t& outValue) override;
        bool ReadAttribute(StringView name, uint64_t& outValue) override;
        bool ReadAttribute(StringView name, float& outValue) override;
        bool ReadAttribute(StringView name, double& outValue) override;
        bool ReadAttribute(StringView name, String& outValue) override;
        bool ReadAttribute(StringView name, PoolString& outValue) override;

        /// The text of the attribute in the DOM, no copy: valid until the next load of this reader
        bool ReadAttributeView(StringView name, StringView& outView) override;

        bool BeginObject(StringView name) override;
        void EndObject() override;

        /// With kGenericElementName (or an empty @p elementName) every child element is an element of the array, whatever it is called.
        /// With any other name only the child elements of that name are: @p count is their number, BeginArrayElement hands out no other,
        /// and the rest are unknown elements of the array ("Load diagnostics" below). A comment or a text is never an element.
        bool BeginArray(StringView name, StringView elementName, size_t& count) override;
        void EndArray() override;
        bool BeginArrayElement() override;
        void EndArrayElement() override;

        void SetStrictValues(bool strict) override {
            _strictValues = strict;
        }
        bool IsStrictValues() const override {
            return _strictValues;
        }

        // Strict layout (see IDeserializer::SetStrictLayout). A scope is checked when it ends, as for the diagnostics below, and so the root
        // by FinishLoad: a repeated attribute, a text between its elements, in a scope that is no array a second element of a name that Read,
        // BeginObject, BeginArray or HasKey asked for (NoteKnownKey leaves the name to its other reader) and, around a root element of a
        // document, a second element or a text. Read of a child element refuses one that holds anything but one text. SkipScope excuses none
        // of this. Every error of the load then has a line, when the load has lines: its own loads of UTF-8 do.
        void SetStrictLayout(bool strict) override {
            _strictLayout = strict;
        }
        bool IsStrictLayout() const override {
            return _strictLayout;
        }

        // Load diagnostics (see IDeserializer::SetDiagnostics). With the mode not Off a scope that ends with an attribute or a child
        // element nobody asked for gives the finding "Unknown attribute|element 'x'" at <scope path>.x, with "did you mean 'y'?" when a
        // name asked in that scope is near. Asked is what counts, not read: Read, ReadAttribute, BeginObject, BeginArray, HasKey and
        // NoteKnownKey name a key, so a value that fails to parse is no unknown key. A scope is checked once, when it ends
        // (EndObject, EndArray, EndArrayElement) or, for the root, at FinishLoad. In an array scope the elements (see BeginArray) are asked
        // for. Children of one name count once. Off without strict layout tracks nothing.
        bool HasKey(StringView name) const override;
        void AttributeNames(Vector<String>& names) const override;
        void NoteKnownKey(StringView name) override;
        void FinishLoad() override;
        void SkipScope() override;

        bool HasErrors() const override;
        const Vector<DeserializeError>& GetErrors() const override;
        void ClearErrors() override;

    protected:
        void AddError(StringView path, StringView message, int32_t line) override;

        /// The element the reads are in, for a subclass that places its errors in the document; empty before a load
        [[nodiscard]] pugi::xml_node GetCurrentNode() const {
            return _nodeStack.empty() ? pugi::xml_node() : _nodeStack.back();
        }

    private:
        /**
         * @brief Drop the document and every node of it that a stack holds, before another one is loaded
         */
        void ResetDocument();

        /// What every load starts without: the open scopes, the lines, the errors and the warnings of the one before
        void ResetReading();

        /**
         * @brief Whether one more open object, array or element would pass ReaderLimits::kMaxXmlNesting; reports it under @p name when it would
         */
        bool IsNestedTooDeep(StringView name);

        /// The first child element of the current node that is named @p name, noted as asked for by a read of it
        pugi::xml_node GetChild(StringView name) const;

        /// GetChild for a Read of the element's text: a missing element is an error, and under strict layout one that holds more than one text
        pugi::xml_node GetValueElement(StringView name);

        pugi::xml_attribute GetAttribute(StringView name) const;

        /**
         * @brief Read of a child element as a T: the whole text must be a value of T with strict values, any text gives one without
         *
         * A missing element is an error. With strict values a malformed text is reported under the name and the target keeps its value.
         */
        template <typename T>
        bool ReadElementValue(StringView name, T& outValue);

        /**
         * @brief Read of an attribute (see ReadElementValue); a missing attribute is false with no error
         */
        template <typename T>
        bool ReadAttributeValue(StringView name, T& outValue);

        template <typename T>
        bool ApplyStrictText(StringView name, StringView text, T& outValue);

        /// What one open node was asked for; in lockstep with _nodeStack while the scopes are tracked. The lists and the text of the names sit in
        /// the deserializer's arena from the mark of the scope on, and CloseScope gives them back.
        struct Scope {
            Scope(pugi::xml_node openNode, LinearArena& arena, const LinearArena::Mark& openMark)
                : node(openNode), mark(openMark), askedAttributes(ArenaAllocator(arena)), askedElements(ArenaAllocator(arena)), readElements(ArenaAllocator(arena)) {}

            pugi::xml_node node;
            LinearArena::Mark mark;
            ArenaVector<StringView> askedAttributes;
            ArenaVector<StringView> askedElements;
            ArenaVector<StringView> readElements;  // under strict layout: the elements a read asked for, not NoteKnownKey; one of each may be there
            bool isArray = false;
            bool takesEveryElement = false;  // an array of elements of any name: no child element of it is unknown
            bool isSkipped = false;          // SkipScope: no key of it is unknown
            bool checked = false;
        };

        /// Whether the open nodes have scopes: the diagnostics and strict layout both need what was asked of them
        bool IsTrackingScopes() const {
            return _strictLayout || GetDiagnostics() != DiagnosticsMode::Off;
        }

        /// Drops every scope and everything the arena holds; no scope is alive afterwards, so no mark is used again
        void DropScopes();

        /// The arena of the scopes, made when first needed: a deserializer that never tracks scopes holds none
        LinearArena& GetScopeArena() const;

        /// Adds @p name to @p names unless it is there; the text is copied into the arena, because a caller's name may be a temporary
        void AddAskedName(ArenaVector<StringView>& names, StringView name) const;

        /// Notes that a key was asked of the current node, as an attribute and / or as a child element (const: HasKey asks too). The scope of
        /// that node, valid until another one opens; nullptr when scopes are not tracked
        Scope* NoteAsked(StringView name, bool asAttribute, bool asElement) const;

        /// Makes a Scope for every open node that has none; all but the innermost count as checked (a mode switched on in the middle of a load did not see them)
        void SyncScopes() const;

        /// Called after a node is pushed on _nodeStack by BeginObject, BeginArray or BeginArrayElement. Its scope, or nullptr when not tracked
        Scope* OpenScope();

        /// Called before a node is popped from _nodeStack: checks its scope and drops it
        void CloseScope();

        void CheckScope(Scope& scope);

        /// @p name of the input as a message quotes it: in quotes, a long one cut
        static String QuoteName(StringView name);

        /// The finding of one unknown name; @p scope gives the names to suggest from
        void ReportUnknown(const Scope& scope, StringView kind, StringView name);

        bool FindingsFull() const;

        /// The strict-layout faults of one scope's node
        void CheckScopeLayout(const Scope& scope);

        /// The faults beside the root element, for a root that is an element of a document
        void CheckAroundRoot(pugi::xml_node root);

        /// Reports each attribute name @p node holds more than once; @p elementKey is the node's name under the current path, empty for the current node
        void CheckRepeatedAttributes(pugi::xml_node node, StringView elementKey);

        /// What a Read of the text of @p element, named @p name, would leave unread
        void CheckValueElement(StringView name, pugi::xml_node element);

        /// A strict-layout fault at the current path + @p key, with the line of @p at; the same one is recorded once
        void ReportLayout(StringView key, StringView message, pugi::xml_node at);

        /// The index of the loaded document's text; an empty one when it has none
        const XmlLineIndex& GetLines() const {
            return _borrowedLines ? *_borrowedLines : _ownLines;
        }

        void DropLines();

        /// Parses a text this deserializer loads itself, under strict layout with the text outside the root and with its lines
        pugi::xml_parse_result ParseDocument(const void* data, size_t size, pugi::xml_encoding encoding);

        pugi::xml_document _document;
        Vector<pugi::xml_node> _nodeStack;
        mutable Vector<Scope> _scopes;
        // Held by pointer: a LinearArena cannot move, a moved deserializer keeps its arena, and the views of the scopes point into it
        mutable UniquePtr<LinearArena> _scopeArena;
        // Two members and no pointer to the own one, which a move would leave behind
        XmlLineIndex _ownLines;
        const XmlLineIndex* _borrowedLines = nullptr;

        struct ArrayContext {
            pugi::xml_node cursor;   // the next element to hand out; empty after the last
            StringView elementName;  // empty: any name; else the DOM's text of the first element, since BeginArray's argument may be a temporary
            size_t index = 0;
            size_t count = 0;
        };
        Vector<ArrayContext> _arrayStack;

        Vector<DeserializeError> _errors;

        bool _strictValues = false;
        bool _strictLayout = false;
    };

}  // namespace BECore
