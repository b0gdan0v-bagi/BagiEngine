#include "PointerTarget3DComponent.h"

#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <Generated/PointerTarget3DComponent.gen.hpp>

namespace BECore {

    void PointerTarget3DComponent::OnTargetRegistered() {
        _registration.Attach(GetNode().TryGetScene(), [this](SceneSpatialSystem& system) { system.AddTarget(*this, {}); });
    }

    void PointerTarget3DComponent::OnDetached() {
        _registration.Detach([this](SceneSpatialSystem& system) { system.RemoveTarget(*this, {}); });
        OnTargetDetached();
    }

    int32_t PointerTarget3DComponent::GetTargetInputOrder() const {
        return Scene::kSpatialInputOrder;
    }

    bool PointerTarget3DComponent::ContainsOutputPoint(float outputX, float outputY) const {
        SceneSpatialSystem* const system = _registration.GetSystem();
        return system != nullptr && system->FindTargetAt({outputX, outputY}) == this;
    }

}  // namespace BECore
