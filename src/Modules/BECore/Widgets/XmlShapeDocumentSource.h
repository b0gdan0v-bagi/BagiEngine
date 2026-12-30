#pragma once

#include <BECore/File/Path.h>
#include <BECore/Scene/SceneSaveControl.h>
#include <BECore/Types/Types.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <BECore/Widgets/OpenDocumentList.h>
#include <BECore/Widgets/XmlShape.h>
#include <expected>

namespace BECore {

    class FileSystem;
    class XmlShapeDocument;

    /**
     * @brief The hand-read configs that have a shape as documents of the `doc_*` methods (`.claude/rules/control-document-api.md`, "Shaped XML documents")
     *
     * Kind `config`, ids `config:<name>` (`config:TextConfig`, `config:project`), so one id is one row: the Config Editor's source leaves the files of
     * this registry to this one, and this source is registered before it. A file of the `config` mount is the game's own over the engine's; the project
     * file (`project.xml`) lies in the project folder, only inside an open project, and is refused under `--content-overlay`, which covers `config/`
     * and `assets/` alone, so a save would write the real project. `Open` keeps the document, with its edits, as long as the source or until Close().
     *
     * The built-in shapes are added by the constructor (`AddBuiltInShapes`), not by namespace-scope registrars: a test executable that links `BECore`
     * as a library drops an object nothing names. A game's own shape is a registrar in its executable.
     */
    class XmlShapeDocumentSource final : public ContentDocumentSource {
    public:
        /// @p fileSystem and @p registry outlive the source; the built-in shapes are added to @p registry. `create` makes a file through @p configs, so
        /// the manager knows the new config; without it, none is made
        explicit XmlShapeDocumentSource(const FileSystem& fileSystem, XmlShapeRegistry& registry = XmlShapeRegistry::GetInstance(), ConfigManagerProvider configs = {});
        ~XmlShapeDocumentSource() override;

        [[nodiscard]] EditorDocumentKind GetKind() const override {
            return EditorDocumentKind::Config;
        }

        void AppendFiles(Vector<EditorDocumentState>& out) override;
        [[nodiscard]] std::expected<ContentDocument*, ControlError> Open(StringView path) override;
        [[nodiscard]] ContentDocument* Find(StringView id) override;
        [[nodiscard]] bool Close(StringView id) override;
        void AppendNewKinds(Vector<NewContentKind>& out) override;
        /// The word `config` at the file of a shape
        [[nodiscard]] std::expected<ContentDocument*, ControlError> Create(const NewContentRequest& request) override;

        /// Appends the `editor_state` row of every open document with unsaved edits
        void AppendUnsaved(Vector<EditorDocumentState>& out) const;

    private:
        /// The name of the document of @p entry: the stem, or the project file without its extension
        [[nodiscard]] static String NameOf(const XmlShapedConfigEntry& entry);
        /// Why `create` makes no file of @p entry, empty when it does
        [[nodiscard]] StringView NoNewFileReason(const XmlShapedConfigEntry& entry) const;
        /// The file of @p entry now, or why there is none to edit
        [[nodiscard]] std::expected<Path, String> FindFileOf(const XmlShapedConfigEntry& entry) const;
        /// The row of @p entry as a document that is not open, or none when its file does not exist
        [[nodiscard]] Optional<EditorDocumentState> RowOf(const XmlShapedConfigEntry& entry) const;

        const FileSystem& _fileSystem;
        XmlShapeRegistry& _registry;
        ConfigManagerProvider _configs;
        OpenDocumentList<XmlShapeDocument> _documents;
    };

}  // namespace BECore
