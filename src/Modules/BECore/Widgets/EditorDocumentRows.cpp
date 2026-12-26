#include "EditorDocumentRows.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/Cook/ContentRoot.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        /// A layer of a mount point a config can lie in
        struct ConfigLayer {
            PoolString mount;
            Path folder;
        };

        /// The layers of `config`, `assets` and the mounts of the content roots, @p contentMounts
        Vector<ConfigLayer> CollectConfigLayers(const FileSystem& fileSystem, Span<const PoolString> contentMounts) {
            Vector<ConfigLayer> layers;
            const auto append = [&fileSystem, &layers](PoolString mount) {
                for (Path& folder : fileSystem.GetMountLayers(mount)) {
                    layers.push_back({mount, std::move(folder)});
                }
            };
            append(MountPoints::config);
            append(MountPoints::assets);
            for (const PoolString mount : contentMounts) {
                if (mount != MountPoints::assets.ToPoolString()) {
                    append(mount);
                }
            }
            return layers;
        }

        /// The virtual path of a file below its deepest layer, as the file watcher reports it; empty for a file of no layer
        String ConfigVirtualPath(const Vector<ConfigLayer>& layers, const Path& realFile) {
            const Path file = AbsoluteNormalPath(realFile);
            const ConfigLayer* best = nullptr;
            for (const ConfigLayer& layer : layers) {
                if (file.IsUnder(layer.folder) && !file.Relative(layer.folder).Empty() && (best == nullptr || layer.folder.View().size() > best->folder.View().size())) {
                    best = &layer;
                }
            }
            if (best == nullptr) {
                return {};
            }
            return Format("{}/{}", best->mount.ToStringView(), file.Relative(best->folder).View());
        }

        void SetConfigPaths(EditorDocumentState& state, const FileSystem& fileSystem, Span<const PoolString> contentMounts, const Path& file) {
            if (!file.Empty()) {
                state.path = ConfigVirtualPath(CollectConfigLayers(fileSystem, contentMounts), file);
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
        const Vector<PoolString>& mounts = manager.GetContentMounts();
        SetConfigPaths(state, manager.GetFileSystem(), {mounts.data(), mounts.size()}, manager.GetConfigFilePath(config));
        // A document of a content root lies in the mount of its root, not in that of the configs
        if (const StringView content = manager.GetContentDocumentPath(config); !content.empty()) {
            state.path = String(content);
        }
        return state;
    }

    EditorDocumentState MakeConfigFileDocument(const FileSystem& fileSystem, StringView name, bool dirty, const Path& file) {
        EditorDocumentState state = MakeDocumentRow(EditorDocumentKind::Config, name, dirty);
        Vector<PoolString> mounts;
        for (const ContentRoot& root : ContentRootRegistry::GetInstance().All()) {
            mounts.push_back(PoolString::Intern(root.mount));
        }
        SetConfigPaths(state, fileSystem, {mounts.data(), mounts.size()}, file);
        return state;
    }

    void AppendConfigFilePaths(const ConfigManager& manager, Vector<PoolString>& out) {
        const Vector<PoolString>& mounts = manager.GetContentMounts();
        const Vector<ConfigLayer> layers = CollectConfigLayers(manager.GetFileSystem(), {mounts.data(), mounts.size()});
        for (const PoolString name : manager.GetAllConfigNames()) {
            if (const String path = ConfigVirtualPath(layers, manager.GetConfigFilePath(name)); !path.empty()) {
                out.push_back(PoolString::Intern(path));
            }
        }
    }

    PoolString FindConfigOfFile(const ConfigManager& manager, StringView virtualPath) {
        if (virtualPath.empty()) {
            return {};
        }
        const Vector<PoolString>& mounts = manager.GetContentMounts();
        const Vector<ConfigLayer> layers = CollectConfigLayers(manager.GetFileSystem(), {mounts.data(), mounts.size()});
        const StringView fileName = PathFilename(virtualPath);
        for (const PoolString name : manager.GetAllConfigNames()) {
            const Path file = manager.GetConfigFilePath(name);
            // The file name first: the virtual path costs a normalised absolute path per config
            if (PathFilename(file.View()) == fileName && StringView(ConfigVirtualPath(layers, file)) == virtualPath) {
                return name;
            }
        }
        return {};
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
