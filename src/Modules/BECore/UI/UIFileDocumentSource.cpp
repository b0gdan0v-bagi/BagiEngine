#include "UIFileDocumentSource.h"

#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIDocumentHotReload.h>
#include <BECore/UI/UIFileDocument.h>
#include <BECore/Widgets/EditorDocumentRows.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        constexpr StringView kScreenExtension = ".ui.xml";
        constexpr NewFilePlace kNewScreenPlace{.folder = "assets/", .suffix = kScreenExtension, .subfolders = true};
        constexpr StringView kNewScreenText = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<ui>\n  <elements>\n  </elements>\n</ui>\n";

        /// How many canvases at and below @p node take their screen from the file @p path
        size_t CountCanvasesOf(const SceneNode& node, PoolString path) {
            size_t count = 0;
            for (const auto& component : node.GetComponents()) {
                const auto* const canvas = component->Cast<UICanvasComponent>();
                count += canvas != nullptr && canvas->_source == path ? 1 : 0;
            }
            for (const auto& child : node.GetChildren()) {
                count += CountCanvasesOf(*child, path);
            }
            return count;
        }

    }  // namespace

    UIFileDocumentSource::UIFileDocumentSource(const FileSystem& fileSystem, ResourceManager& resources, SceneProvider activeScene)
        : _fileSystem(fileSystem), _resources(resources), _activeScene(std::move(activeScene)) {}

    UIFileDocumentSource::~UIFileDocumentSource() = default;

    void UIFileDocumentSource::AppendFiles(Vector<EditorDocumentState>& out) {
        Vector<const UIFileDocument*> listed;
        for (const PoolString path : ListScreens()) {
            if (const UIFileDocument* const open = FindOpen(path.ToStringView())) {
                out.push_back(open->GetInfo());
                listed.push_back(open);
            } else {
                out.push_back(MakeUIFileDocument(_fileSystem, path, false));
            }
        }
        // One whose file is gone since it was opened
        for (const auto& document : _documents) {
            if (eastl::find(listed.begin(), listed.end(), document.get()) == listed.end()) {
                out.push_back(document->GetInfo());
            }
        }
    }

    std::expected<ContentDocument*, ControlError> UIFileDocumentSource::Open(StringView path) {
        if (!path.ends_with(kScreenExtension)) {
            return nullptr;
        }
        if (UIFileDocument* const open = FindOpen(path)) {
            return open;
        }
        // A client's spelling is compared with the disk's: a file system that ignores case would take another one
        const Vector<PoolString> screens = ListScreens();
        const auto file = eastl::find_if(screens.begin(), screens.end(), [path](PoolString screen) { return screen.ToStringView() == path; });
        if (file == screens.end()) {
            return nullptr;
        }
        auto document = MakeUnique<UIFileDocument>(_fileSystem, *file, [this](PoolString saved, Vector<String>& notes) { OnSaved(saved, notes); });
        if (auto read = document->Refresh(); !read) {
            return std::unexpected(std::move(read.error()));
        }
        _documents.push_back(std::move(document));
        return _documents.back().get();
    }

    void UIFileDocumentSource::AppendNewKinds(Vector<NewContentKind>& out) {
        out.push_back({.create = NewContentWords::kScreen,
                       .path = kNewScreenPlace.Pattern(),
                       .suggested = "assets/ui/screen.ui.xml",
                       .document = EditorDocumentKind::UIDocument,
                       .asset = AssetKind::UiDocument});
    }

    std::expected<ContentDocument*, ControlError> UIFileDocumentSource::Create(const NewContentRequest& request) {
        if (request.create != NewContentWords::kScreen) {
            return nullptr;
        }
        const StringView path = request.path;
        if (const auto fits = CheckNewDocumentPath(request.create, kNewScreenPlace, path); !fits) {
            return std::unexpected(fits.error());
        }
        // An open document outlives its file, with the edits a new one would drop
        if (FindOpen(path) != nullptr || _fileSystem.Exists(path)) {
            return RefuseTakenPath(path);
        }
        const Path target = _fileSystem.WriteTarget(_fileSystem.PathInTopLayer(path));
        if (target.Empty() || !WriteFileAtomically(target.View(), kNewScreenText)) {
            return std::unexpected(MakeControlError(ContentDocumentErrors::kSaveFailed, Format("'{}' cannot be written", path)));
        }
        std::expected<ContentDocument*, ControlError> opened = Open(path);
        // A folder spelled in another case than the disk's takes the file and lists it under its own name
        if (!opened || *opened == nullptr) {
            if (const auto removed = RemoveFile(target.View()); !removed) {
                LOG_WARNING("The new screen '{}' was not removed: {}", target.View(), removed.error());
            }
            return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, Format("'{}' is not listed under this spelling: spell the folders as doc_list does", path)));
        }
        NoteProjectFileWritten(_fileSystem, target);
        return opened;
    }

    ContentDocument* UIFileDocumentSource::Find(StringView id) {
        const Optional<StringView> path = DocumentIdName(EditorDocumentKind::UIDocument, id);
        return path ? FindOpen(*path) : nullptr;
    }

    bool UIFileDocumentSource::Close(StringView id) {
        const Optional<StringView> path = DocumentIdName(EditorDocumentKind::UIDocument, id);
        const UIFileDocument* const open = path ? FindOpen(*path) : nullptr;
        if (open == nullptr || open->HasUnsavedEdits()) {
            return false;
        }
        _documents.erase(eastl::find_if(_documents.begin(), _documents.end(), [open](const auto& document) { return document.get() == open; }));
        return true;
    }

    void UIFileDocumentSource::AppendUnsaved(Vector<EditorDocumentState>& out) const {
        for (const auto& document : _documents) {
            if (document->HasUnsavedEdits()) {
                out.push_back(document->GetInfo());
            }
        }
    }

    Vector<PoolString> UIFileDocumentSource::ListScreens() const {
        // The file system matches the last extension alone
        const Array<StringView, 1> extensions{".xml"};
        Vector<PoolString> files = _fileSystem.EnumerateFiles(MountPoints::assets, extensions);
        files.erase(eastl::remove_if(files.begin(), files.end(), [](PoolString file) { return !file.ToStringView().ends_with(kScreenExtension); }), files.end());
        return files;
    }

    UIFileDocument* UIFileDocumentSource::FindOpen(StringView path) const {
        const auto found = eastl::find_if(_documents.begin(), _documents.end(), [path](const auto& document) { return document->GetPath().ToStringView() == path; });
        return found != _documents.end() ? found->get() : nullptr;
    }

    void UIFileDocumentSource::OnSaved(PoolString path, Vector<String>& notes) {
        // At the call, since the watch may be late or lose it
        if (CoreManager::GetUIDocumentHotReload().Reload(path.ToStringView())) {
            return;
        }
        _resources.Evict(path.ToStringView());
        Scene* const scene = _activeScene ? _activeScene() : nullptr;
        if (scene == nullptr) {
            return;
        }
        if (const size_t canvases = CountCanvasesOf(scene->GetRootNode(), path); canvases > 0) {
            notes.push_back(Format("the active scene holds {} canvas(es) that show the screen: they keep the old elements until the scene is loaded again", canvases));
        }
    }

}  // namespace BECore
