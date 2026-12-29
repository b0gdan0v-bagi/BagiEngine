#include "LocalLightComponent.h"

#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <Generated/LocalLightComponent.gen.hpp>

namespace BECore {

    void LocalLightComponent::OnAttached() {
        if (Scene* const scene = GetNode().TryGetScene()) {
            _system = &scene->GetOrMakeSystem<SceneSpatialSystem>();
            _system->AddLocalLight(*this, {});
        }
    }

    void LocalLightComponent::OnDetached() {
        if (_system != nullptr) {
            _system->RemoveLocalLight(*this, {});
            _system = nullptr;
        }
    }

    void LocalLightComponent::ReportProblems(const SceneNode& /*node*/, ComponentProblems& problems) const {
        problems.RequirePositive(_range, "range", "the range");
    }

    LocalLight LocalLightComponent::MakePointLight(const Mat4& world) const {
        return {.position = world.TransformPoint({}), .color = _color, .intensity = _intensity, .range = _range};
    }

}  // namespace BECore
