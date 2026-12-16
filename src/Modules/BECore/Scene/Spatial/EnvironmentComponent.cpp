#include "EnvironmentComponent.h"

#include <BECore/Scene/Scene.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <Generated/EnvironmentComponent.gen.hpp>

namespace BECore {

    void EnvironmentComponent::OnAttached() {
        if (Scene* const scene = GetNode().TryGetScene()) {
            _system = &scene->GetOrMakeSystem<SceneSpatialSystem>();
            _system->AddEnvironment(*this, {});
        }
    }

    void EnvironmentComponent::OnDetached() {
        if (_system != nullptr) {
            _system->RemoveEnvironment(*this, {});
            _system = nullptr;
        }
    }

    Fog3D EnvironmentComponent::MakeFog() const {
        return {.color = _fogColor, .density = _fogEnabled ? _fogDensity : 0.0f, .heightFalloff = _fogHeightFalloff, .baseHeight = _fogBaseHeight, .startDistance = _fogStartDistance};
    }

}  // namespace BECore
