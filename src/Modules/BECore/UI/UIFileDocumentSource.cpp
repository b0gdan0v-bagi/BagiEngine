#include "UIFileDocumentSource.h"

#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIDocumentHotReload.h>
#include <BECore/UI/UIFileDocument.h>
#include <BECore/Widgets/EditorDocumentRows.h>
#include <BECore/Widgets/NewContentFile.h>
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
        : _fileSystem(fileSystem), _resources(resources), _activeScene(std::move(activeScene)), _documents([](const UIFileDocument& document) { return document.GetPath().ToStringView(); }) {}

    UIFileDocumentSource::~UIFileDocumentSource() = default;

    void UIFileDocumentSource::AppendFiles(Vector<EditorDocumentState>& out) {
        Vector<const UIFileDocument*> listed;
        for (const PoolString path : ListScreens()) {
            if (const UIFileDocument* const open = _documents.Find(path.ToStringView())) {
                out.push_back(open->GetInfo());
                listed.push_back(open);
            } else {
                out.push_back(MakeUIFileDocument(_fileSystem, path, false));
            }
        }
        _documents.AppendUnlisted(listed, out);
    }

    std::expected<ContentDocument*, ControlError> UIFileDocumentSource::Open(StringView path) {
        if (!path.ends_with(kScreenExtension)) {
            return nullptr;
        }
        if (UIFileDocument* const open = _documents.Find(path)) {
            return open;
        }
        const Optional<PoolString> file = FindListedFile(ListScreens(), path);
        if (!file) {
            return nullptr;
        }
        return _documents.Add(MakeUnique<UIFileDocument>(_fileSystem, *file, [this](PoolString saved, Vector<String>& notes) { OnSaved(saved, notes); }));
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
        if (_documents.Find(path) != nullptr || _fileSystem.Exists(path)) {
            return RefuseTakenPath(path);
        }
        return WriteNewContentFile(_fileSystem, path, kNewScreenText, [this, path] { return Open(path); });
    }

    ContentDocument* UIFileDocumentSource::Find(StringView id) {
        const Optional<StringView> path = DocumentIdName(EditorDocumentKind::UIDocument, id);
        return path ? _documents.Find(*path) : nullptr;
    }

    bool UIFileDocumentSource::Close(StringView id) {
        const Optional<StringView> path = DocumentIdName(EditorDocumentKind::UIDocument, id);
        return path && _documents.Close(*path);
    }

    void UIFileDocumentSource::AppendUnsaved(Vector<EditorDocumentState>& out) const {
        _documents.AppendUnsaved(out);
    }

    Vector<PoolString> UIFileDocumentSource::ListScreens() const {
        // The file system matches the last extension alone
        const Array<StringView, 1> extensions{".xml"};
        Vector<PoolString> files = _fileSystem.EnumerateFiles(MountPoints::assets, extensions);
        files.erase(eastl::remove_if(files.begin(), files.end(), [](PoolString file) { return !file.ToStringView().ends_with(kScreenExtension); }), files.end());
        return files;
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
