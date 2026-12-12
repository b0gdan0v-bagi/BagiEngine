#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Widgets/ContentDocuments.h>

namespace BECore {

    class FileSystem;
    class MaterialDocument;
    class ShaderLibrary;

    /**
     * @brief The `.material.xml` files as documents of the `doc_*` methods (`.claude/rules/control-document-api.md`, "Materials")
     *
     * Lists the material files of the `assets` and `config` mount points and the open documents. `Open` takes the virtual path of one as the disk
     * spells it and keeps the document, with its edits, as long as the source; a file that does not read is `not_editable` and is not kept.
     * A file under `config/` is also a config of the program and may look like a node file, so this source is asked before those of the two.
     */
    class MaterialDocumentSource final : public ContentDocumentSource {
    public:
        /// @p fileSystem and @p shaders outlive the source
        MaterialDocumentSource(const FileSystem& fileSystem, ShaderLibrary& shaders);
        ~MaterialDocumentSource() override;

        [[nodiscard]] EditorDocumentKind GetKind() const override {
            return EditorDocumentKind::Material;
        }

        void AppendFiles(Vector<EditorDocumentState>& out) override;
        [[nodiscard]] std::expected<ContentDocument*, ControlError> Open(StringView path) override;
        [[nodiscard]] ContentDocument* Find(StringView id) override;

        /// Appends the `editor_state` row of every open document with unsaved edits
        void AppendUnsaved(Vector<EditorDocumentState>& out) const;

    private:
        /// The material files of both mount points, as the disk spells them
        [[nodiscard]] Vector<PoolString> ListFiles() const;
        /// The open document of the virtual path @p path, or null
        [[nodiscard]] MaterialDocument* FindOpen(StringView path) const;

        const FileSystem& _fileSystem;
        ShaderLibrary& _shaders;
        Vector<UniquePtr<MaterialDocument>> _documents;  // in the order they were opened
    };

}  // namespace BECore
