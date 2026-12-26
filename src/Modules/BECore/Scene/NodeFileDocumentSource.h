#pragma once

#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneSaveControl.h>
#include <BECore/Types/Types.h>
#include <BECore/Widgets/ContentDocuments.h>

namespace BECore {

    class FileSystem;
    class NodeFileDocument;

    /**
     * @brief The node files as documents of the `doc_*` methods (`.claude/rules/control-document-api.md`)
     *
     * Lists the loaded XML configs whose root is a `<node>` and the open documents. `Open` takes the virtual path of a node file as the disk spells it
     * and keeps the document, with its edits, as long as the source or until Close(); a node file that does not load is `not_editable` and is not kept. A save notes the
     * instances of the file in the active scene that do not take it at once (NodeFileDocument).
     */
    class NodeFileDocumentSource final : public ContentDocumentSource {
    public:
        /// @p fileSystem outlives the source; @p configs may give null, and then only the open documents are listed
        NodeFileDocumentSource(const FileSystem& fileSystem, ConfigManagerProvider configs, SceneProvider activeScene);
        ~NodeFileDocumentSource() override;

        [[nodiscard]] EditorDocumentKind GetKind() const override {
            return EditorDocumentKind::NodeFile;
        }

        void AppendFiles(Vector<EditorDocumentState>& out) override;
        [[nodiscard]] std::expected<ContentDocument*, ControlError> Open(StringView path) override;
        [[nodiscard]] ContentDocument* Find(StringView id) override;
        [[nodiscard]] bool Close(StringView id) override;
        void AppendNewKinds(Vector<NewContentKind>& out) override;
        /// An empty node named as its file, below `config/nodes`
        [[nodiscard]] std::expected<ContentDocument*, ControlError> Create(const NewContentRequest& request) override;

        /// Appends the `editor_state` row of every open document with unsaved edits
        void AppendUnsaved(Vector<EditorDocumentState>& out) const;

    private:
        /// The open document of the reference @p ref, or null
        [[nodiscard]] NodeFileDocument* FindOpen(StringView ref) const;

        const FileSystem& _fileSystem;
        ConfigManagerProvider _configs;
        SceneProvider _activeScene;
        Vector<UniquePtr<NodeFileDocument>> _documents;  // in the order they were opened
    };

}  // namespace BECore
