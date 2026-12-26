#include "SceneManager.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/InputMap.h>
#include <BECore/Memory/MemTag.h>
#include <EASTL/algorithm.h>
#include <Generated/SceneManager.gen.hpp>

namespace BECore {

    void SceneManager::Initialize() {
        BE_PROFILE_SCOPE("SceneManager::Initialize");
        BE_MEM_TAG(Scene);
        Activate(_scenes.empty() ? nullptr : _scenes[0].Get());
    }

    void SceneManager::UpdateAll() const {
        if (_activeScene) {
            _activeScene->Update();
        }
    }

    void SceneManager::DrawAll() const {
        if (_activeScene) {
            _activeScene->Draw();
        }
    }

    Scene* SceneManager::GetActiveScene() const {
        return _activeScene;
    }

    void SceneManager::SetActiveScene(PoolString name) {
        BE_PROFILE_SCOPE("SceneManager::SetActiveScene");
        BE_MEM_TAG(Scene);
        if (name.Empty()) {
            return;
        }
        Scene* scene = GetSceneByName(name);
        if (!scene) {
            LOG_ERROR("SceneManager: scene '{}' not found", name.ToStringView());
            return;
        }
        if (_activeScene == scene) {
            return;
        }
        Activate(scene);
    }

    void SceneManager::Activate(Scene* scene) {
        // An on-screen control of the screen that goes away is not drawn again and must not keep its input held
        CoreManager::GetInputMap().ReleasePointers();
        if (_activeScene) {
            _activeScene->SetActive(false, {});
        }
        _activeScene = scene;
        if (_activeScene) {
            _activeScene->SetActive(true, {});
        }
    }

    Scene* SceneManager::GetSceneByName(PoolString name) const {
        for (const auto& scene : _scenes) {
            if (scene && scene->GetName() == name) {
                return scene.Get();
            }
        }
        return nullptr;
    }

    Span<const IntrusivePtr<Scene>> SceneManager::GetScenes() const {
        return {_scenes.data(), _scenes.size()};
    }

    bool SceneManager::AddScene(IntrusivePtr<Scene> scene) {
        if (!scene || GetSceneByName(scene->GetName()) != nullptr) {
            return false;
        }
        BE_MEM_TAG(Scene);
        scene->Initialize();
        _scenes.push_back(eastl::move(scene));
        return true;
    }

    bool SceneManager::RemoveScene(Scene& scene) {
        if (&scene == _activeScene) {
            return false;
        }
        const auto found = eastl::find_if(_scenes.begin(), _scenes.end(), [&scene](const IntrusivePtr<Scene>& held) { return held.Get() == &scene; });
        if (found == _scenes.end()) {
            return false;
        }
        // The scene dies after the list has let go of it, not inside the erase
        const IntrusivePtr<Scene> removed = *found;
        _scenes.erase(found);
        return true;
    }

    void SceneManager::TakeScenes(SceneManager& from) {
        BE_MEM_TAG(Scene);
        const PoolString shown = _activeScene != nullptr ? _activeScene->GetName() : PoolString();
        Activate(nullptr);
        // Held to the end: the old scenes die once the list holds the new ones
        const Vector<IntrusivePtr<Scene>> old = std::exchange(_scenes, std::exchange(from._scenes, {}));
        from._activeScene = nullptr;
        Scene* const same = shown.Empty() ? nullptr : GetSceneByName(shown);
        Activate(same != nullptr || _scenes.empty() ? same : _scenes[0].Get());
    }

    void SceneManager::ClearEditorFlags() {
        for (const auto& scene : _scenes) {
            if (scene) {
                scene->ClearEditorFlags();
            }
        }
    }

}  // namespace BECore
