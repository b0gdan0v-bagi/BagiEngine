#include "MaterialDocumentSource.h"

#include <BECore/Config/XmlDocument.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/Renderer/Material/MaterialDocument.h>
#include <BECore/Renderer/Material/MaterialLoader.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Widgets/EditorDocumentRows.h>
#include <BECore/Widgets/NewContentFile.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        constexpr NewFilePlace kNewMaterialPlace{.folder = "assets/", .suffix = kMaterialFileSuffix, .subfolders = true};

    }  // namespace

    MaterialDocumentSource::MaterialDocumentSource(const FileSystem& fileSystem, ShaderLibrary& shaders, ResourceManager& resources)
        : _fileSystem(fileSystem), _shaders(shaders), _resources(resources) {}

    MaterialDocumentSource::~MaterialDocumentSource() = default;

    void MaterialDocumentSource::AppendFiles(Vector<EditorDocumentState>& out) {
        Vector<const MaterialDocument*> listed;
        for (const PoolString path : ListFiles()) {
            if (const MaterialDocument* const open = FindOpen(path.ToStringView())) {
                out.push_back(open->GetInfo());
                listed.push_back(open);
            } else {
                out.push_back(MakeMaterialDocument(_fileSystem, path, false));
            }
        }
        // One whose file is gone since it was opened
        for (const auto& document : _documents) {
            if (eastl::find(listed.begin(), listed.end(), document.get()) == listed.end()) {
                out.push_back(document->GetInfo());
            }
        }
    }

    std::expected<ContentDocument*, ControlError> MaterialDocumentSource::Open(StringView path) {
        if (!path.ends_with(kMaterialFileSuffix)) {
            return nullptr;
        }
        if (MaterialDocument* const open = FindOpen(path)) {
            return open;
        }
        // A client's spelling is compared with the disk's: a file system that ignores case would take another one
        const Vector<PoolString> files = ListFiles();
        const auto file = eastl::find_if(files.begin(), files.end(), [path](PoolString listed) { return listed.ToStringView() == path; });
        if (file == files.end()) {
            return nullptr;
        }
        auto document = MakeUnique<MaterialDocument>(_fileSystem, _shaders, *file);
        if (auto read = document->Refresh(); !read) {
            return std::unexpected(std::move(read.error()));
        }
        document->Follow(_resources.Load<MaterialResource>(file->ToStringView()));
        _documents.push_back(std::move(document));
        return _documents.back().get();
    }

    void MaterialDocumentSource::AppendNewKinds(Vector<NewContentKind>& out) {
        out.push_back({.create = NewContentWords::kMaterial,
                       .path = kNewMaterialPlace.Pattern(),
                       .suggested = "assets/materials/material.material.xml",
                       .of = _shaders.GetNames(),
                       .document = EditorDocumentKind::Material,
                       .asset = AssetKind::Material});
    }

    std::expected<ContentDocument*, ControlError> MaterialDocumentSource::Create(const NewContentRequest& request) {
        if (request.create != NewContentWords::kMaterial) {
            return nullptr;
        }
        const StringView path = request.path;
        if (const auto fits = CheckNewDocumentPath(request.create, kNewMaterialPlace, path); !fits) {
            return std::unexpected(fits.error());
        }
        pugi::xml_document document;
        pugi::xml_node root = document.append_child("Material");
        if (!request.of.empty()) {
            // Compared as text: a client's name is never interned
            const Vector<ShaderId> shaders = _shaders.GetNames();
            const auto shader = eastl::find_if(shaders.begin(), shaders.end(), [&request](ShaderId name) { return name.ToStringView() == request.of; });
            if (shader == shaders.end()) {
                return std::unexpected(
                    MakeControlError(ControlErrors::kInvalidParams, Format("'{}' is no shader of the library: the 'of' of doc_list {{creatable: true}} names them", ShownClientText(request.of))));
            }
            root.append_attribute("shader").set_value(shader->ToStringView().data());
        }
        // An open document outlives its file, with the edits a new one would drop
        if (FindOpen(path) != nullptr || _fileSystem.Exists(path)) {
            return RefuseTakenPath(path);
        }
        XmlDocument text;
        text.LoadFromNode(root);
        return WriteNewContentFile(_fileSystem, path, text.ToText(), [this, path] { return Open(path); });
    }

    ContentDocument* MaterialDocumentSource::Find(StringView id) {
        const Optional<StringView> path = DocumentIdName(EditorDocumentKind::Material, id);
        return path ? FindOpen(*path) : nullptr;
    }

    bool MaterialDocumentSource::Close(StringView id) {
        const Optional<StringView> path = DocumentIdName(EditorDocumentKind::Material, id);
        const MaterialDocument* const open = path ? FindOpen(*path) : nullptr;
        if (open == nullptr || open->HasUnsavedEdits()) {
            return false;
        }
        _documents.erase(eastl::find_if(_documents.begin(), _documents.end(), [open](const auto& document) { return document.get() == open; }));
        return true;
    }

    void MaterialDocumentSource::AppendUnsaved(Vector<EditorDocumentState>& out) const {
        for (const auto& document : _documents) {
            if (document->HasUnsavedEdits()) {
                out.push_back(document->GetInfo());
            }
        }
    }

    void MaterialDocumentSource::StartWatching(FileWatcher& watcher) {
        const auto takeIn = [this](FileChange& change) { TakeInFile(change); };
        _assetsWatch = watcher.WatchFolder(PoolString(MountPoints::assets).ToStringView(), takeIn, "MaterialDocumentSource");
        _configWatch = watcher.WatchFolder(PoolString(MountPoints::config).ToStringView(), takeIn, "MaterialDocumentSource");
    }

    void MaterialDocumentSource::StopWatching() {
        _assetsWatch.Reset();
        _configWatch.Reset();
    }

    void MaterialDocumentSource::TakeInFile(FileChange& change) {
        const StringView path = change.virtualPath.ToStringView();
        if (!path.ends_with(kMaterialFileSuffix)) {
            return;
        }
        const auto keep = [&change, path](StringView reason) {
            LOG_WARNING("Material file '{}': the last state stays: {}", path, reason);
            change.ok = false;
            change.error = String(reason);
        };
        if (MaterialDocument* const open = FindOpen(path)) {
            if (const auto read = open->Refresh(); !read) {
                keep(read.error().message);
            }
            return;
        }
        const IntrusivePtr<IResource> cached = _resources.GetCache().Get(change.virtualPath);
        if (auto* const material = dynamic_cast<MaterialResource*>(cached.Get())) {
            std::expected<MaterialAsset, Vector<String>> asset = ReadMaterialFile(_fileSystem, path);
            if (!asset) {
                keep(asset.error().front());
                return;
            }
            material->Reload(std::move(*asset));
        }
    }

    Vector<PoolString> MaterialDocumentSource::ListFiles() const {
        // The file system matches the last extension alone
        const Array<StringView, 1> extensions{".xml"};
        Vector<PoolString> files;
        for (const PoolString mount : {PoolString(MountPoints::assets), PoolString(MountPoints::config)}) {
            for (const PoolString file : _fileSystem.EnumerateFiles(mount, extensions)) {
                if (file.ToStringView().ends_with(kMaterialFileSuffix)) {
                    files.push_back(file);
                }
            }
        }
        return files;
    }

    MaterialDocument* MaterialDocumentSource::FindOpen(StringView path) const {
        const auto found = eastl::find_if(_documents.begin(), _documents.end(), [path](const auto& document) { return document->GetPath().ToStringView() == path; });
        return found != _documents.end() ? found->get() : nullptr;
    }

}  // namespace BECore
