#include "BoneAttachmentSystem.h"

#include <BECore/Scene/Scene.h>
#include <BECore/Scene/Spatial/BoneAttachmentComponent.h>
#include <Events/SceneEvents.h>

namespace BECore {

    BoneAttachmentSystem::BoneAttachmentSystem(Scene& scene) : _scene(scene) {
        Subscribe<SceneEvents::SceneUpdateEvent, &BoneAttachmentSystem::OnSceneUpdate>(this);
    }

    void BoneAttachmentSystem::Add(BoneAttachmentComponent& component, PassKey<BoneAttachmentComponent>) {
        _components.push_back(&component);
    }

    void BoneAttachmentSystem::Remove(BoneAttachmentComponent& component, PassKey<BoneAttachmentComponent>) {
        _components.erase(eastl::remove(_components.begin(), _components.end(), &component), _components.end());
    }

    void BoneAttachmentSystem::Follow() {
        for (BoneAttachmentComponent* const component : _components) {
            if (component->IsEnabled()) {
                component->Follow(_scene.GetRootNode(), _pathSegment, {});
            }
        }
    }

    void BoneAttachmentSystem::OnSceneUpdate(const SceneEvents::SceneUpdateEvent& /*event*/) {
        if (_scene.IsActive()) {
            Follow();
        }
    }

}  // namespace BECore
