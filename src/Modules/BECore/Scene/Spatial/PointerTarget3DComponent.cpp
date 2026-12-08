#include "PointerTarget3DComponent.h"

#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <Generated/PointerTarget3DComponent.gen.hpp>

namespace BECore {

    void PointerTarget3DComponent::OnTargetRegistered() {
        if (Scene* const scene = GetNode().TryGetScene()) {
            _system = &scene->GetOrMakeSystem<SceneSpatialSystem>();
            _system->AddTarget(*this, {});
        }
    }

    void PointerTarget3DComponent::OnDetached() {
        if (_system != nullptr) {
            _system->RemoveTarget(*this, {});
            _system = nullptr;
        }
        OnTargetDetached();
    }

    int32_t PointerTarget3DComponent::GetTargetInputOrder() const {
        return Scene::kSpatialInputOrder;
    }

    bool PointerTarget3DComponent::ContainsOutputPoint(float outputX, float outputY) const {
        return _system != nullptr && _system->FindTargetAt({outputX, outputY}) == this;
    }

}  // namespace BECore
