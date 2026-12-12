#include "MaterialDocumentSource.h"

#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/Renderer/Material/MaterialDocument.h>
#include <BECore/Widgets/EditorDocumentRows.h>
#include <EASTL/algorithm.h>

namespace BECore {

    MaterialDocumentSource::MaterialDocumentSource(const FileSystem& fileSystem, ShaderLibrary& shaders) : _fileSystem(fileSystem), _shaders(shaders) {}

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
        _documents.push_back(std::move(document));
        return _documents.back().get();
    }

    ContentDocument* MaterialDocumentSource::Find(StringView id) {
        const Optional<StringView> path = DocumentIdName(EditorDocumentKind::Material, id);
        return path ? FindOpen(*path) : nullptr;
    }

    void MaterialDocumentSource::AppendUnsaved(Vector<EditorDocumentState>& out) const {
        for (const auto& document : _documents) {
            if (document->HasUnsavedEdits()) {
                out.push_back(document->GetInfo());
            }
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
