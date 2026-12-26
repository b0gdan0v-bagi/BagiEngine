#pragma once

#include <BECore/File/Path.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <BECore/Widgets/EditorDocuments.h>

namespace BECore {

    class ConfigManager;
    class FileSystem;

    /// Whether @p state is a file of the editor itself and no content of an app: below `config/panels/`, or one of the editor's own configs
    /// (`EditorConfig`, `EditorWorkspaces`, `WidgetsConfig`, `FieldHelpConfig`, `PlayWidgetsConfig`). A function of `path` alone, so an app's file of the same name is
    /// the editor's too
    [[nodiscard]] bool IsEditorOwnedDocument(const EditorDocumentState& state);

    /// The scope of @p state: `Editor` when `IsEditorOwnedDocument`, else `App`
    [[nodiscard]] EditorDocumentScope DocumentScopeOf(const EditorDocumentState& state);

    /// The ids of the app's documents with unsaved edits, the scene aside: what a Play reads from the files as they were saved, since it starts from the
    /// edited scene itself
    [[nodiscard]] Vector<String> CollectUnsavedAppDocuments(const EditorDocuments& documents);

    /// A row with the id `<kind>:<name>` and no file
    [[nodiscard]] EditorDocumentState MakeDocumentRow(EditorDocumentKind kind, StringView name, bool dirty);

    /// The `<name>` of @p id when it is an id of a document of @p kind, as `MakeDocumentRow` spells it. A view into @p id, which is client text
    [[nodiscard]] Optional<StringView> DocumentIdName(EditorDocumentKind kind, StringView id);

    /**
     * @brief The `editor_state` row of a document that is a config of @p manager (the scene file, the selected config, the sprite library)
     *
     * `id` is `<kind>:<name>`. `path` is the virtual path of the config's file, `file` the real file a save writes (`FileSystem::WriteTarget`: the
     * overlay's with `--content-overlay`, also before the first save); both are empty for a config the manager does not know. No ImGui: the caller
     * passes the flags it already keeps.
     */
    [[nodiscard]] EditorDocumentState MakeConfigDocument(const ConfigManager& manager, EditorDocumentKind kind, StringView name, bool dirty, PoolString config);

    /// Appends the virtual path of the file of each config of @p manager that lies on `config`, `assets` or a content root's mount
    void AppendConfigFilePaths(const ConfigManager& manager, Vector<PoolString>& out);

    /// The config of @p manager whose file is at @p virtualPath, or an empty name; the inverse of `AppendConfigFilePaths`
    [[nodiscard]] PoolString FindConfigOfFile(const ConfigManager& manager, StringView virtualPath);

    /// The `config` row of a file of the `config` mount that a panel reads itself and not through the manager; @p file is where it is, or where a
    /// save would make it (both paths of the row are empty for an empty one)
    [[nodiscard]] EditorDocumentState MakeConfigFileDocument(const FileSystem& fileSystem, StringView name, bool dirty, const Path& file);

    /// The row of the `.ui.xml` screen at the virtual path @p path, which is also its name
    [[nodiscard]] EditorDocumentState MakeUIFileDocument(const FileSystem& fileSystem, PoolString path, bool dirty);

    /// The row of the `.material.xml` file at the virtual path @p path, which is also its name
    [[nodiscard]] EditorDocumentState MakeMaterialDocument(const FileSystem& fileSystem, PoolString path, bool dirty);

    /// The row of the node file @p ref (always dirty: it is listed only while edits wait for it), `path` as `SceneNodeFiles` resolves it
    [[nodiscard]] EditorDocumentState MakeNodeFileDocument(const FileSystem& fileSystem, PoolString ref);

}  // namespace BECore
