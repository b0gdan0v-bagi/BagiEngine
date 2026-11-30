#pragma once

#include <BECore/Edit/CommandHistory.h>
#include <BECore/File/Path.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Scene/SceneDocumentAccess.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <cstddef>
#include <expected>

namespace BECore {

    class FileSystem;
    class SceneNode;

    /**
     * @brief A node file edited as data, as a document of the `doc_*` methods: no scene and no live node holds it
     *
     * An address names a node by its path below the file's node (without `node`, that node itself); an id is `invalid_params`. A write takes a new
     * name too. What the document keeps, writes and does when the file changes: `CLAUDE.md` of this folder, "Node file documents". Main thread only.
     */
    class NodeFileDocument final : public ContentDocument {
    public:
        /// How many instances of a node file the active scene holds
        using CountInstances = MoveOnlyFunction<size_t(PoolString ref)>;

        /// The document of the node file @p ref in @p fileSystem, which outlives it. Nothing is read before the first Refresh() or operation. With
        /// instances that @p countInstances finds, a save that writes the file notes that they keep the old values
        NodeFileDocument(const FileSystem& fileSystem, PoolString ref, CountInstances countInstances = {}) : _fileSystem(fileSystem), _ref(ref), _countInstances(std::move(countInstances)) {}

        /**
         * @brief Reads the file, or takes in what changed in it since it was last read; every operation below but GetInfo() does it first
         *
         * `not_editable`, with the reason, for a file that is gone or does not load; the document then keeps what it holds.
         */
        [[nodiscard]] std::expected<void, ControlError> Refresh();

        [[nodiscard]] PoolString GetRef() const {
            return _ref;
        }

        /// Whether the document loads otherwise than the file did when last read
        [[nodiscard]] bool HasUnsavedEdits() const {
            return _current != _base;
        }

        [[nodiscard]] EditorDocumentState GetInfo() const override;
        [[nodiscard]] std::expected<PropertyValue, ControlError> Get(const ContentAddress& address) override;
        [[nodiscard]] std::expected<void, ControlError> Set(const ContentAddress& address, const PropertyValue& value) override;
        [[nodiscard]] std::expected<void, ControlError> WriteSnapshot(const ContentAddress& address, JsonWriter& writer) override;
        [[nodiscard]] std::expected<Vector<String>, ControlError> Save() override;

        /// Takes back the newest write that is applied; `NothingToDo` also after a change of the file, which drops the steps
        [[nodiscard]] std::expected<EditResult, ControlError> Undo();

        /// Applies the write the last Undo() took back
        [[nodiscard]] std::expected<EditResult, ControlError> Redo();

    private:
        /// What an address names in a node made from the current form for one request
        struct Loaded {
            IntrusivePtr<SceneNode> root;
            SceneDocumentTarget at;
        };

        /// Refresh(), answering the file that was read
        [[nodiscard]] std::expected<Path, ControlError> ReadFile();
        [[nodiscard]] std::expected<Loaded, ControlError> Load(const ContentAddress& address);
        bool Apply(IEditCommand& command, EditSide side);

        const FileSystem& _fileSystem;
        PoolString _ref;
        CountInstances _countInstances;
        // The state is data: two normal forms, each the compact text of a `<node>`
        String _base;      ///< What the file loads as
        String _current;   ///< The base with the unsaved edits
        String _fileText;  ///< The bytes _base was read from; empty before the first read
        CommandHistory _history;
    };

}  // namespace BECore
