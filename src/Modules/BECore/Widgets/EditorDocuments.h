#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <cstdint>

namespace BECore {

    namespace EditorControlErrors {
        /// What a method of the editor's documents answers outside the Editor run mode
        inline constexpr StringView kNotEditor = "not_editor";
    }  // namespace EditorControlErrors

    /// What an editor document is: the active scene, a node file the pending UI edits patch, a selected config, a library (the Sprite Library), a
    /// `.ui.xml` screen, a `.material.xml` file, the open document of an app (`Widgets/AppDocuments`)
    CORE_ENUM(EditorDocumentKind, uint8_t, Scene, NodeFile, Config, Library, UIDocument, Material, AppDocument)

    /// The name of @p kind on the wire and in the ids (`scene`, `nodeFile`, `config`, `library`, `uiDocument`, `material`, `appDocument`): lower camel case, which a reflected
    /// enum would not write
    [[nodiscard]] PoolString EditorDocumentKindName(EditorDocumentKind kind);

    /// Whose a document is: the app's content, or the editor's own (its panels' layouts and its configs); `doc_list` tells them apart
    CORE_ENUM(EditorDocumentScope, uint8_t, App, Editor)

    /// The name of @p scope on the wire (`app`, `editor`)
    [[nodiscard]] PoolString EditorDocumentScopeName(EditorDocumentScope scope);

    /// One document of an editor panel as `editor_state` reports it (`.claude/rules/control-editor-api.md`)
    struct EditorDocumentState {
        String id;  ///< Unique among the documents, `<kind>:<name>`; the order of the answer
        EditorDocumentKind kind = EditorDocumentKind::Scene;
        String name;
        bool dirty = false;
        String path;           ///< The virtual path a save names
        String file;           ///< The real file a save writes (the overlay's with `--content-overlay`)
        bool blocked = false;  ///< Its source would refuse to save it for now (a play session, an attached program, a scene that is not open), so SaveAll() leaves it
    };

    /// The unsaved documents by what EditorDocuments::SaveAll() would do with each, every list sorted by `id` with one row a file (a row a scene, though scenes share one)
    struct EditorUnsavedDocuments {
        Vector<EditorDocumentState> saveable;  ///< what it writes
        Vector<EditorDocumentState> blocked;   ///< what its source refuses for now
        Vector<EditorDocumentState> held;      ///< what it never writes: no saver, or dirty in two sources
    };

    class EditorDocuments;

    /**
     * @brief Keeps one source of an EditorDocuments registered: the source is removed when the handle is destroyed or Reset().
     *
     * It must not outlive the EditorDocuments (CoreManager's one outlives every widget). Main thread only.
     */
    class EditorDocumentsHandle {
    public:
        EditorDocumentsHandle() = default;
        ~EditorDocumentsHandle();

        EditorDocumentsHandle(const EditorDocumentsHandle&) = delete;
        EditorDocumentsHandle& operator=(const EditorDocumentsHandle&) = delete;
        EditorDocumentsHandle(EditorDocumentsHandle&& other) noexcept;
        EditorDocumentsHandle& operator=(EditorDocumentsHandle&& other) noexcept;

        /// Removes the source now
        void Reset();

    private:
        friend class EditorDocuments;

        EditorDocumentsHandle(EditorDocuments* owner, uint64_t token) : _owner(owner), _token(token) {}

        EditorDocuments* _owner = nullptr;
        uint64_t _token = 0;
    };

    /**
     * @brief The documents the editor panels have open, for the control method `editor_state` and for a save of everything unsaved.
     * `CoreManager::GetEditorDocuments()`.
     *
     * A panel adds a source that appends the state of its documents when asked: the data is the panel's own flags, not drawn state, so a closed panel
     * keeps reporting. Its saver writes one of them by id; a document that stays unsaved (no saver, a refusal, a failed write) stays dirty in the
     * source, which is how a caller learns of it. A write that finds its file changed and drops the edits leaves a clean row with nothing written:
     * the saver says so by ReportLost(), and GetLost() is how a caller learns of that. Main thread only.
     */
    class EditorDocuments {
    public:
        /// Appends the documents of one panel to the vector
        using Source = MoveOnlyFunction<void(Vector<EditorDocumentState>&)>;
        /// Writes the unsaved document @p id that the source of the same Add() reported
        using Saver = MoveOnlyFunction<void(StringView id)>;

        EditorDocuments() = default;
        EditorDocuments(const EditorDocuments&) = delete;
        EditorDocuments& operator=(const EditorDocuments&) = delete;

        /// Registers @p source until the handle ends. Sources and savers must not add or remove sources while they run
        [[nodiscard]] EditorDocumentsHandle Add(Source source, Saver saver = {});

        /// The documents of every source sorted by `id`; of two with the same `id` the one of the earlier source stays
        [[nodiscard]] Vector<EditorDocumentState> Collect() const;

        /**
         * @brief Calls the saver of each source once for every dirty row the source reports and does not block, the rows read before the first write
         *
         * A document dirty in two sources, by its id or by the file (`path`) a save writes, is saved by neither: the write of one makes the other drop
         * its edits. The exception is a `nodeFile` row held twice: each writer of a node file keeps the other's changes, so both save it. The node files a
         * source lists next to a dirty scene are written by the scene's save, so they are held with it.
         */
        void SaveAll();

        /// Whether a row of any source with unsaved edits names the file @p virtualPath, a row Collect() hides for an earlier one of its id too. A source
        /// that asks about its own file leaves its rows out meanwhile. Allocates
        [[nodiscard]] bool HasUnsavedEditsOf(StringView virtualPath) const;

        /// For a saver: its write of @p id dropped the unsaved edits, as the file had changed
        void ReportLost(StringView id);

        /// The ids reported since the last SaveAll() started
        [[nodiscard]] const Vector<String>& GetLost() const {
            return _lost;
        }

        /// What SaveAll() would write now and what it would leave. Allocates, so it is read after a cause and not on every frame
        [[nodiscard]] EditorUnsavedDocuments CollectUnsaved() const;

    private:
        friend class EditorDocumentsHandle;

        struct Entry {
            uint64_t token = 0;
            Source source;
            Saver saver;
        };

        /// The rows of each source, in the order of the sources
        [[nodiscard]] Vector<Vector<EditorDocumentState>> ReadRows() const;
        void Remove(uint64_t token);

        Vector<Entry> _sources;
        Vector<String> _lost;
        uint64_t _nextToken = 1;
    };

}  // namespace BECore
