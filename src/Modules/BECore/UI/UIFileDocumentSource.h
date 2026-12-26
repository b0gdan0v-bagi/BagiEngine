#pragma once

#include <BECore/Scene/SceneControl.h>
#include <BECore/Types/Types.h>
#include <BECore/Widgets/ContentDocuments.h>

namespace BECore {

    class FileSystem;
    class ResourceManager;
    class UIFileDocument;

    /**
     * @brief The `.ui.xml` screens as documents of the `doc_*` methods (`.claude/rules/control-document-api.md`)
     *
     * Lists the screen files of the `assets` mount point and the open documents. `Open` takes the virtual path of one as the disk spells it and keeps
     * the document, with its edits, as long as the source or until Close(); a screen that does not load is `not_editable` and is not kept. After a save
     * `UIDocumentHotReload` takes the file in at the call; while nothing watches, the file is dropped from the resource cache, so a later load reads it, and the canvases of the
     * active scene that show it, which keep the old elements, are noted.
     */
    class UIFileDocumentSource final : public ContentDocumentSource {
    public:
        /// @p fileSystem and @p resources outlive the source
        UIFileDocumentSource(const FileSystem& fileSystem, ResourceManager& resources, SceneProvider activeScene);
        ~UIFileDocumentSource() override;

        [[nodiscard]] EditorDocumentKind GetKind() const override {
            return EditorDocumentKind::UIDocument;
        }

        void AppendFiles(Vector<EditorDocumentState>& out) override;
        [[nodiscard]] std::expected<ContentDocument*, ControlError> Open(StringView path) override;
        [[nodiscard]] ContentDocument* Find(StringView id) override;
        [[nodiscard]] bool Close(StringView id) override;
        void AppendNewKinds(Vector<NewContentKind>& out) override;
        [[nodiscard]] std::expected<ContentDocument*, ControlError> Create(const NewContentRequest& request) override;

        /// Appends the `editor_state` row of every open document with unsaved edits
        void AppendUnsaved(Vector<EditorDocumentState>& out) const;

    private:
        /// The screen files of the `assets` mount point, as the disk spells them
        [[nodiscard]] Vector<PoolString> ListScreens() const;
        /// The open document of the virtual path @p path, or null
        [[nodiscard]] UIFileDocument* FindOpen(StringView path) const;
        void OnSaved(PoolString path, Vector<String>& notes);

        const FileSystem& _fileSystem;
        ResourceManager& _resources;
        SceneProvider _activeScene;
        Vector<UniquePtr<UIFileDocument>> _documents;  // in the order they were opened
    };

}  // namespace BECore
