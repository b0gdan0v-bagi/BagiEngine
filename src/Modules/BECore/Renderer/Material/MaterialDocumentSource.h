#pragma once

#include <BECore/FileSystem/FileWatcher.h>
#include <BECore/Types/Types.h>
#include <BECore/Widgets/ContentDocuments.h>

namespace BECore {

    class FileSystem;
    class MaterialDocument;
    class ResourceManager;
    class ShaderLibrary;

    /**
     * @brief The `.material.xml` files as documents of the `doc_*` methods (`.claude/rules/control-document-api.md`, "Materials")
     *
     * Lists the material files of the `assets` and `config` mount points and the open documents. `Open` takes the virtual path of one as the disk
     * spells it and keeps the document, with its edits, as long as the source or until Close(); a file that does not read is `not_editable` and is not kept.
     * A file under `config/` is also a config of the program and may look like a node file, so this source is asked before those of the two.
     *
     * An open document follows its file's resource, so a component shows the unsaved edits. While watching, a changed file reaches that resource
     * too, whether a document is open or not; one that no longer reads leaves it as it was.
     */
    class MaterialDocumentSource final : public ContentDocumentSource {
    public:
        /// @p fileSystem, @p shaders and @p resources outlive the source
        MaterialDocumentSource(const FileSystem& fileSystem, ShaderLibrary& shaders, ResourceManager& resources);
        ~MaterialDocumentSource() override;

        [[nodiscard]] EditorDocumentKind GetKind() const override {
            return EditorDocumentKind::Material;
        }

        void AppendFiles(Vector<EditorDocumentState>& out) override;
        [[nodiscard]] std::expected<ContentDocument*, ControlError> Open(StringView path) override;
        [[nodiscard]] ContentDocument* Find(StringView id) override;
        /// `of` of the row is every shader the library knows, as `doc_set` of `shader` takes them
        void AppendNewKinds(Vector<NewContentKind>& out) override;
        /// Below `assets` only
        [[nodiscard]] std::expected<ContentDocument*, ControlError> Create(const NewContentRequest& request) override;

        /// The material's resource stays in the cache as the document left it (the file's form, with no unsaved edits): components may hold it
        [[nodiscard]] bool Close(StringView id) override;

        /// Appends the `editor_state` row of every open document with unsaved edits
        void AppendUnsaved(Vector<EditorDocumentState>& out) const;

        /// Takes in the changes of the material files of both mount points as @p watcher delivers them, until StopWatching()
        void StartWatching(FileWatcher& watcher);
        void StopWatching();

    private:
        /// The material files of both mount points, as the disk spells them
        [[nodiscard]] Vector<PoolString> ListFiles() const;
        /// The open document of the virtual path @p path, or null
        [[nodiscard]] MaterialDocument* FindOpen(StringView path) const;
        void TakeInFile(FileChange& change);

        const FileSystem& _fileSystem;
        ShaderLibrary& _shaders;
        ResourceManager& _resources;
        FileWatchHandle _assetsWatch;
        FileWatchHandle _configWatch;
        Vector<UniquePtr<MaterialDocument>> _documents;  // in the order they were opened
    };

}  // namespace BECore
