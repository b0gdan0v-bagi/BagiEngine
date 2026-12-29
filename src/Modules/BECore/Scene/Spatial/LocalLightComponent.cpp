#include "LocalLightComponent.h"

#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <Generated/LocalLightComponent.gen.hpp>

namespace BECore {

    void LocalLightComponent::OnAttached() {
        _registration.Attach(GetNode().TryGetScene(), [this](SceneSpatialSystem& system) { system.AddLocalLight(*this, {}); });
    }

    void LocalLightComponent::OnDetached() {
        _registration.Detach([this](SceneSpatialSystem& system) { system.RemoveLocalLight(*this, {}); });
    }

    void LocalLightComponent::ReportProblems(const SceneNode& /*node*/, ComponentProblems& problems) const {
        problems.RequirePositive(_range, "range", "the range");
    }

    LocalLight LocalLightComponent::MakePointLight(const Mat4& world) const {
        return {.position = world.TransformPoint({}), .color = _color, .intensity = _intensity, .range = _range};
    }

}  // namespace BECore
