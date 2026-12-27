#include "ViewportDragScene.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>

namespace BECore {

    Scene* FindActiveScene() {
        const SceneManager* const sceneManager = CoreManager::FindSceneManager();
        return sceneManager != nullptr ? sceneManager->GetActiveScene() : nullptr;
    }

    Scene* FindDragScene(Scene* activeScene, const Scene* dragScene) {
        if (activeScene == dragScene) {
            return activeScene;
        }
        if (const SceneManager* const sceneManager = CoreManager::FindSceneManager()) {
            for (const IntrusivePtr<Scene>& scene : sceneManager->GetScenes()) {
                if (scene.Get() == dragScene) {
                    return scene.Get();
                }
            }
        }
        return nullptr;
    }

}  // namespace BECore
