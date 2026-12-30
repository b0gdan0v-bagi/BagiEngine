#include "ControlNodeLinks.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>

namespace BECore {

    SceneNode* FindLiveNode(uint64_t id) {
        const SceneManager* const scenes = CoreManager::FindSceneManager();
        if (scenes == nullptr) {
            return nullptr;
        }
        for (const IntrusivePtr<Scene>& scene : scenes->GetScenes()) {
            if (SceneNode* const node = FindNodeByRuntimeId(scene->GetRootNode(), id)) {
                return node->IsPendingRemoval() ? nullptr : node;
            }
        }
        return nullptr;
    }

}  // namespace BECore
