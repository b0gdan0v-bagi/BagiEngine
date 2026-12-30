#include "UIDocumentHotReload.h"

#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/File/Path.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/UI/UICanvasWalk.h>
#include <BECore/UI/UIDocument.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        /// Calls @p visit for every canvas of the loaded scenes with the scene it is in
        void ForEachCanvas(FunctionRef<void(Scene&, UICanvasComponent&)> visit) {
            const SceneManager* const scenes = CoreManager::FindSceneManager();
            if (!scenes) {
                return;
            }
            for (const IntrusivePtr<Scene>& scene : scenes->GetScenes()) {
                if (scene) {
                    WalkUICanvases(scene->GetRootNode(), [](const SceneNode&) { return false; }, [&](const SceneNode&, IntrusivePtr<UICanvasComponent> canvas) { visit(*scene, *canvas); });
                }
            }
        }

        /// A screen or a sheet one may link, by the name of the file
        bool IsScreenFile(StringView path) {
            return path.ends_with(".ui.xml") || path.ends_with(".ui.html") || path.ends_with(".css");
        }

        /// The canvas that steps address may be out of the scene, where no rebuild reaches it and nothing says which screen it showed
        void DropStepsOfGoneCanvases(SceneEditHistory& history) {
            const SceneManager* const scenes = CoreManager::FindSceneManager();
            if (!scenes) {
                return;
            }
            for (const IntrusivePtr<Scene>& scene : scenes->GetScenes()) {
                if (scene && history.AddressesGoneCanvas(*scene)) {
                    history.DropSteps();
                }
            }
        }

        /// Whether a change of @p changed concerns the screen @p path: it is the file, a folder above it or a file it links
        bool Concerns(StringView changed, PoolString path, const UIDocument* document) {
            return PathIsUnder(path.ToStringView(), changed) || (document && document->Links(changed));
        }

    }  // namespace

    UIDocumentHotReload::UIDocumentHotReload(const FileSystem& fileSystem, ResourceManager& resources) : _fileSystem(fileSystem), _resources(resources) {}

    void UIDocumentHotReload::StartWatching(FileWatcher& watcher) {
        _watch = watcher.WatchFolder(PoolString(MountPoints::assets).ToStringView(), [this](FileChange& change) { TakeInFile(change); }, "UIDocumentHotReload");
    }

    void UIDocumentHotReload::StopWatching() {
        _watch.Reset();
        _rebuiltInPlay.clear();
    }

    void UIDocumentHotReload::DropStepsAfterPlay() {
        const Vector<PoolString> rebuilt = eastl::exchange(_rebuiltInPlay, {});
        if (rebuilt.empty()) {
            return;
        }
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        ForEachCanvas([&](Scene& scene, UICanvasComponent& canvas) {
            if (history.IsBoundTo(scene) && eastl::find(rebuilt.begin(), rebuilt.end(), canvas._source) != rebuilt.end()) {
                history.DropSteps();
            }
        });
        DropStepsOfGoneCanvases(history);
    }

    bool UIDocumentHotReload::Reload(StringView path) {
        if (!_watch.IsActive() || !PathIsUnder(path, PoolString(MountPoints::assets).ToStringView()) || !_fileSystem.Exists(path)) {
            return false;
        }
        // A broken file is logged there and the old screen stays
        FileChange change{PoolString::Intern(path)};
        TakeInFile(change);
        return true;
    }

    void UIDocumentHotReload::TakeInFile(FileChange& change) {
        const StringView changed = change.virtualPath.ToStringView();
        // A removed file keeps the screen that is shown
        if (!_fileSystem.Exists(changed)) {
            return;
        }
        const Vector<PoolString> screens = FindScreens(changed);
        // A screen with no canvas left may have left the cache too: there is nothing to compare it with, so it counts as changed
        if (screens.empty() && IsScreenFile(changed)) {
            if (!CoreManager::GetPlaySession().IsEditing()) {
                _rebuiltInPlay.push_back(change.virtualPath);
            }
            DropStepsOfGoneCanvases(CoreManager::GetSceneEditHistory());
        }
        for (const PoolString path : screens) {
            if (_fileSystem.Exists(path.ToStringView())) {
                TakeInScreen(path, change);
            }
        }
    }

    Vector<PoolString> UIDocumentHotReload::FindScreens(StringView changed) const {
        Vector<PoolString> screens;
        const auto add = [&screens](PoolString path) {
            if (eastl::find(screens.begin(), screens.end(), path) == screens.end()) {
                screens.push_back(path);
            }
        };
        ForEachCanvas([&](Scene&, UICanvasComponent& canvas) {
            if (!canvas._source.Empty() && Concerns(changed, canvas._source, canvas.GetDocument())) {
                add(canvas._source);
            }
        });
        _resources.GetCache().ForEach([&](PoolString path, IResource& resource) {
            const auto* const document = dynamic_cast<const UIDocument*>(&resource);
            if (document && Concerns(changed, path, document)) {
                add(path);
            }
        });
        return screens;
    }

    void UIDocumentHotReload::TakeInScreen(PoolString path, FileChange& change) {
        const IntrusivePtr<IResource> loaded = _resources.LoadUncached(path);
        auto* const document = dynamic_cast<UIDocument*>(loaded.Get());
        UIScreenContent checked;
        if (!document || document->IsBroken() || !document->Instantiate(checked)) {
            String error = Format("cannot reload the screen '{}', the old one stays", path.ToStringView());
            LOG_WARNING("UIDocumentHotReload: {}", error);
            change.ok = false;
            change.error = std::move(error);
            return;
        }
        // Noted by the screen, not by the canvas: the Stop may bring back one that the Play took away
        const IntrusivePtr<IResource> shown = _resources.GetCache().Get(path);
        const auto* const old = dynamic_cast<const UIDocument*>(shown.Get());
        const bool differs = !(old && old->HasSameContent(*document));
        if (!CoreManager::GetPlaySession().IsEditing() && differs) {
            _rebuiltInPlay.push_back(path);
        }
        _resources.Replace(path, loaded);

        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        const IntrusivePtr<UIDocument> fresh(document);
        ForEachCanvas([&](Scene& scene, UICanvasComponent& canvas) {
            // The steps address elements by path, and the authored ones move when the file gains or loses one
            if (canvas._source == path && canvas.ReplaceDocument(fresh, {}) && history.IsBoundTo(scene)) {
                history.DropSteps();
            }
        });
        if (differs) {
            DropStepsOfGoneCanvases(history);
        }
    }

}  // namespace BECore
