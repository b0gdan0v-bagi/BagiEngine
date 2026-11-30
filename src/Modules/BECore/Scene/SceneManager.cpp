#include "SceneManager.h"

#include <BECore/Memory/MemTag.h>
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

    void SceneManager::ClearEditorFlags() {
        for (const auto& scene : _scenes) {
            if (scene) {
                scene->ClearEditorFlags();
            }
        }
    }

}  // namespace BECore
