#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/Edit/CommandHistory.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Scene/SceneControlNode.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <cstddef>
#include <expected>

namespace BECore {

    class ContentFindings;
    struct ContentCheckSources;

    /// Error codes of the `doc_*` methods beyond ControlErrors, the property codes and `not_editor`
    namespace ContentDocumentErrors {
        inline constexpr StringView kUnknownDocument = "unknown_document";
        inline constexpr StringView kUnsupportedKind = "unsupported_kind";
        inline constexpr StringView kSaveFailed = "save_failed";
    }  // namespace ContentDocumentErrors

    /// What `doc_open {create}` makes
    CORE_ENUM(NewDocumentKind, uint8_t, Bindings, Screen, Config)

    /// The word of @p kind in `create`
    [[nodiscard]] StringView NewDocumentKindName(NewDocumentKind kind);

    /**
     * @brief The `invalid_params` of a path at which no document of @p kind is made: `config/<name>.xml` for a config and bindings, `.ui.xml` below
     * `assets/` for a screen
     *
     * Every name below the mount is a plain one, so a path that passes is spelled as the file system lists it.
     */
    [[nodiscard]] std::expected<void, ControlError> CheckNewDocumentPath(NewDocumentKind kind, StringView path);

    /// The refusal of `create` for a path or a name that is in use
    [[nodiscard]] std::unexpected<ControlError> RefuseTakenPath(StringView path);

    /// What a client names inside a document; which members a kind takes is its own rule. Client text: compared, never interned
    struct ContentAddress {
        String path;  ///< A property path; empty only for a snapshot
        Optional<SceneNodeRef> node;
        Optional<String> component;  ///< The type name of a component of `node`
        size_t index = 0;            ///< Which component of that type, from 0
    };

    /// The `invalid_params` of an address with a node, a component or an index, for a document that takes a path alone
    [[nodiscard]] std::expected<void, ControlError> RequirePathAddress(const ContentAddress& address);

    /**
     * @brief One document the `doc_*` methods reach (`.claude/rules/control-document-api.md`)
     *
     * Owned by its source. The errors are what the client is told: a code of the protocol and a message. Main thread only.
     */
    class ContentDocument {
    public:
        virtual ~ContentDocument() = default;

        /// The document as a row of `doc_list`, as it is now: a save may move `file` (a content overlay)
        [[nodiscard]] virtual EditorDocumentState GetInfo() const = 0;

        /// The leaf value at @p address
        [[nodiscard]] virtual std::expected<PropertyValue, ControlError> Get(const ContentAddress& address) = 0;

        /// Writes the value `doc_get` answers for @p address: the leaf of Get(), unless the kind reads more than a leaf as one value
        [[nodiscard]] virtual std::expected<void, ControlError> WriteValue(const ContentAddress& address, JsonWriter& writer);

        /// Writes the leaf at @p address by the write rules of a client (`SetClientProperty`); a refused write changes nothing
        [[nodiscard]] virtual std::expected<void, ControlError> Set(const ContentAddress& address, const PropertyValue& value) = 0;

        /**
         * @brief Replaces what @p address names (a leaf, an object, a whole list, an element) by @p value, read through reflection like a snapshot of the kind
         *
         * Strict and all or nothing: a refused call leaves no step and no mark. Answers whether anything changed; a value equal to the held one is no step. A kind that
         * does not override it answers `not_editable` and says what to use instead.
         */
        [[nodiscard]] virtual std::expected<bool, ControlError> Put(const ContentAddress& address, JsonView value);

        /**
         * @brief Puts an element into the list @p address ends at, at @p at (the end when empty)
         *
         * @p type names a class of the list's factory (looked up, never interned); @p element is the new element as a file would hold it, a default one without.
         * One step; a refused call leaves none. A kind that does not override it answers `not_editable`.
         */
        [[nodiscard]] virtual std::expected<ListEditResult, ControlError> ListInsert(const ContentAddress& address, Optional<size_t> at, StringView type, Optional<JsonView> element);

        /// Takes the element at @p at out of the list @p address ends at, as one step; a kind that does not override it answers `not_editable`
        [[nodiscard]] virtual std::expected<ListEditResult, ControlError> ListRemove(const ContentAddress& address, size_t at);

        /// Writes what @p address names, the whole document for an empty path, as exactly one JSON value; after an error the caller drops what was written
        [[nodiscard]] virtual std::expected<void, ControlError> WriteSnapshot(const ContentAddress& address, JsonWriter& writer) = 0;

        /**
         * @brief Writes the unsaved edits into the file; success with nothing to write when there are none
         *
         * Answers what the writer could not keep as it was, a line each.
         */
        [[nodiscard]] virtual std::expected<Vector<String>, ControlError> Save() = 0;

        /**
         * @brief Adds to @p findings what is wrong with the document as it is, its unsaved edits included (`content_validate`)
         *
         * Writes no file and keeps the unsaved edits. A kind that does not override it answers `unsupported_kind`.
         */
        [[nodiscard]] virtual std::expected<void, ControlError> Validate(const ContentCheckSources& sources, ContentFindings& findings);

        /**
         * @brief The steps of the document's edits, to read: null for a kind that keeps none (the default)
         *
         * A kind does first what each of its operations does (a file is read again, and one that is gone is `not_editable`), so what is read is what the
         * document holds now. Valid until the next call that may change the document.
         */
        [[nodiscard]] virtual std::expected<CommandHistory*, ControlError> GetHistory();

        /**
         * @brief The history of GetHistory() as it is, with no read of any file: for a reader that asks every frame, and to mark steps kept
         *
         * Null for a kind that keeps none (the default). Its steps may be of a file that changed since, which the next operation drops.
         */
        [[nodiscard]] virtual CommandHistory* PeekSteps() {
            return nullptr;
        }

        /// Undoes or redoes the steps up to @p position of GetHistory() (`CommandHistory::JumpTo`), with what the kind does after a step; `NothingToDo` by default
        [[nodiscard]] virtual std::expected<EditResult, ControlError> JumpTo(size_t position);
    };

    /**
     * @brief The documents of one kind that can be opened for editing. A pointer to a document is good while the request that got it runs
     *
     * Every name and path comes from a client: compare it as text, never intern it. Main thread only.
     */
    class ContentDocumentSource {
    public:
        virtual ~ContentDocumentSource() = default;

        [[nodiscard]] virtual EditorDocumentKind GetKind() const = 0;

        /// Appends a row for every file of the source, open or not
        virtual void AppendFiles(Vector<EditorDocumentState>& out) = 0;

        /**
         * @brief Opens the document of the file @p path (a virtual path); opening an open one gives it as it is
         *
         * Null when the file is none of this source's, so that the next source is asked; an error when the source knows the file and refuses it.
         */
        [[nodiscard]] virtual std::expected<ContentDocument*, ControlError> Open(StringView path) = 0;

        /// The open document of the id @p id, or null
        [[nodiscard]] virtual ContentDocument* Find(StringView id) = 0;

        /**
         * @brief Writes the file @p path, which CheckNewDocumentPath() took, as an empty document of @p kind and opens it
         *
         * The file goes into the top writable layer. A path a layer holds and a name the source can make no document of are refused with nothing
         * written. Null when the source makes none of @p kind, which is the default.
         */
        [[nodiscard]] virtual std::expected<ContentDocument*, ControlError> Create(NewDocumentKind kind, StringView path);

        /**
         * @brief Closes the open document of the id @p id when it has no unsaved edits; true when it did
         *
         * For a caller that opened a document itself to read it. A pointer to the document, and its history, is dead afterwards: a window that
         * got the document through Open() holds one, so only a document the caller found closed may be closed. The default has no document to close.
         */
        [[nodiscard]] virtual bool Close(StringView id);
    };

    class ContentDocuments;

    /**
     * @brief Keeps one source of a ContentDocuments registered: the source is removed when the handle is destroyed or Reset().
     *
     * It must outlive neither the ContentDocuments nor, once registered, its source: declare it after the source. Main thread only.
     */
    class ContentDocumentsHandle {
    public:
        ContentDocumentsHandle() = default;
        ~ContentDocumentsHandle();

        ContentDocumentsHandle(const ContentDocumentsHandle&) = delete;
        ContentDocumentsHandle& operator=(const ContentDocumentsHandle&) = delete;
        ContentDocumentsHandle(ContentDocumentsHandle&& other) noexcept;
        ContentDocumentsHandle& operator=(ContentDocumentsHandle&& other) noexcept;

        /// Removes the source now
        void Reset();

    private:
        friend class ContentDocuments;

        ContentDocumentsHandle(ContentDocuments& owner, ContentDocumentSource& source) : _owner(&owner), _source(&source) {}

        ContentDocuments* _owner = nullptr;
        ContentDocumentSource* _source = nullptr;
    };

    /**
     * @brief The sources of editable documents, for the `doc_*` control methods. `CoreManager::GetContentDocuments()`.
     *
     * A source must not add or remove sources while it is asked. Main thread only.
     */
    class ContentDocuments {
    public:
        /// The documents NoteClientDocument() keeps
        static constexpr size_t kMaxClientDocuments = 32;

        ContentDocuments() = default;
        ContentDocuments(const ContentDocuments&) = delete;
        ContentDocuments& operator=(const ContentDocuments&) = delete;

        /// Registers @p source, once, until the handle ends
        [[nodiscard]] ContentDocumentsHandle Add(ContentDocumentSource& source);

        /// Whether a source of @p kind is registered
        [[nodiscard]] bool Supports(EditorDocumentKind kind) const;

        /// Appends the files of every source, or of the sources of @p kind
        void AppendFiles(Optional<EditorDocumentKind> kind, Vector<EditorDocumentState>& out);

        /// `ContentDocumentSource::Open` of the sources in the order they were added, until one knows the file; null when none does
        [[nodiscard]] std::expected<ContentDocument*, ControlError> Open(StringView path);

        /// `ContentDocumentSource::Create` of the sources in order, until one makes @p kind; null when none does
        [[nodiscard]] std::expected<ContentDocument*, ControlError> Create(NewDocumentKind kind, StringView path);

        /// The open document of the id @p id, of the earliest source that has it; null when none does
        [[nodiscard]] ContentDocument* Find(StringView id);

        /// `ContentDocumentSource::Close` of the sources in order, until one closes it; false when none does. No `doc_*` method calls it: a client has no close
        [[nodiscard]] bool Close(StringView id);

        /// Remembers that a client wrote the document @p id, so that a list of what clients changed finds it with Find(); past kMaxClientDocuments the
        /// one written longest ago is forgotten
        void NoteClientDocument(StringView id);

        /// The ids of NoteClientDocument(), the one written last at the end; a document of one may be closed
        [[nodiscard]] Span<const String> GetClientDocuments() const {
            return {_clientDocuments.data(), _clientDocuments.size()};
        }

    private:
        friend class ContentDocumentsHandle;

        void Remove(const ContentDocumentSource& source);

        Vector<ContentDocumentSource*> _sources;
        Vector<String> _clientDocuments;
    };

}  // namespace BECore
