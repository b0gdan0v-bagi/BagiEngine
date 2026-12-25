#include "EditorDocumentRows.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        /// The virtual path of a file of the config mount point: below its deepest layer, as the file watcher reports it
        String ConfigVirtualPath(const FileSystem& fileSystem, const Path& realFile) {
            const Path file = AbsoluteNormalPath(realFile);
            const Path* best = nullptr;
            const Vector<Path> layers = fileSystem.GetMountLayers(MountPoints::config);
            for (const Path& layer : layers) {
                if (file.IsUnder(layer) && !file.Relative(layer).Empty() && (best == nullptr || layer.View().size() > best->View().size())) {
                    best = &layer;
                }
            }
            if (best == nullptr) {
                return {};
            }
            return Format("{}/{}", PoolString(MountPoints::config).ToStringView(), file.Relative(*best).View());
        }

        void SetConfigPaths(EditorDocumentState& state, const FileSystem& fileSystem, const Path& file) {
            if (!file.Empty()) {
                state.path = ConfigVirtualPath(fileSystem, file);
                state.file = String(fileSystem.WriteTarget(file).View());
            }
        }

        /// The row of a document of one content file, named by its virtual path @p path
        EditorDocumentState MakeContentFileRow(const FileSystem& fileSystem, EditorDocumentKind kind, PoolString path, bool dirty) {
            EditorDocumentState state = MakeDocumentRow(kind, path.ToStringView(), dirty);
            state.path = String(path.ToStringView());
            const Path resolved = fileSystem.ResolvePath(state.path);
            if (!resolved.Empty()) {
                state.file = String(fileSystem.WriteTarget(resolved).View());
            }
            return state;
        }

        constexpr StringView kEditorPanelsFolder = "config/panels/";

        /// The editor's own configs at the top of the config mount
        constexpr Array<StringView, 5> kEditorConfigFiles = {"config/EditorConfig.xml", "config/EditorWorkspaces.xml", "config/WidgetsConfig.xml", "config/FieldHelpConfig.xml",
                                                             "config/PlayWidgetsConfig.xml"};

    }  // namespace

    bool IsEditorOwnedDocument(const EditorDocumentState& state) {
        const StringView path = state.path;
        return path.starts_with(kEditorPanelsFolder) || eastl::find(kEditorConfigFiles.begin(), kEditorConfigFiles.end(), path) != kEditorConfigFiles.end();
    }

    EditorDocumentScope DocumentScopeOf(const EditorDocumentState& state) {
        return IsEditorOwnedDocument(state) ? EditorDocumentScope::Editor : EditorDocumentScope::App;
    }

    Vector<String> CollectUnsavedAppDocuments(const EditorDocuments& documents) {
        Vector<String> ids;
        for (EditorDocumentState& state : documents.Collect()) {
            if (state.dirty && state.kind != EditorDocumentKind::Scene && DocumentScopeOf(state) == EditorDocumentScope::App) {
                ids.push_back(std::move(state.id));
            }
        }
        return ids;
    }

    EditorDocumentState MakeDocumentRow(EditorDocumentKind kind, StringView name, bool dirty) {
        EditorDocumentState state;
        state.kind = kind;
        state.name = String(name);
        state.dirty = dirty;
        state.id = Format("{}:{}", EditorDocumentKindName(kind).ToStringView(), name);
        return state;
    }

    Optional<StringView> DocumentIdName(EditorDocumentKind kind, StringView id) {
        const StringView prefix = EditorDocumentKindName(kind).ToStringView();
        if (!id.starts_with(prefix) || !id.substr(prefix.size()).starts_with(':')) {
            return std::nullopt;
        }
        return id.substr(prefix.size() + 1);
    }

    EditorDocumentState MakeConfigDocument(const ConfigManager& manager, EditorDocumentKind kind, StringView name, bool dirty, PoolString config) {
        EditorDocumentState state = MakeDocumentRow(kind, name, dirty);
        SetConfigPaths(state, manager.GetFileSystem(), manager.GetConfigFilePath(config));
        // A document of a content root lies in the mount of its root, not in that of the configs
        if (const StringView content = manager.GetContentDocumentPath(config); !content.empty()) {
            state.path = String(content);
        }
        return state;
    }

    EditorDocumentState MakeConfigFileDocument(const FileSystem& fileSystem, StringView name, bool dirty, const Path& file) {
        EditorDocumentState state = MakeDocumentRow(EditorDocumentKind::Config, name, dirty);
        SetConfigPaths(state, fileSystem, file);
        return state;
    }

    EditorDocumentState MakeUIFileDocument(const FileSystem& fileSystem, PoolString path, bool dirty) {
        return MakeContentFileRow(fileSystem, EditorDocumentKind::UIDocument, path, dirty);
    }

    EditorDocumentState MakeMaterialDocument(const FileSystem& fileSystem, PoolString path, bool dirty) {
        return MakeContentFileRow(fileSystem, EditorDocumentKind::Material, path, dirty);
    }

    EditorDocumentState MakeNodeFileDocument(const FileSystem& fileSystem, PoolString ref) {
        EditorDocumentState state = MakeDocumentRow(EditorDocumentKind::NodeFile, ref.ToStringView(), true);
        state.path = Format("{}/{}{}", kNodeFilesMountPoint, ref.ToStringView(), kNodeFileExtension);
        const Path resolved = fileSystem.ResolvePath(state.path);
        if (!resolved.Empty()) {
            state.file = String(fileSystem.WriteTarget(resolved).View());
        }
        return state;
    }

}  // namespace BECore
