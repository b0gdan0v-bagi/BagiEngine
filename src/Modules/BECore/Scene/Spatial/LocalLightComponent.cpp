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
        // Negated, so that a NaN is reported too
        if (!(_range > 0.0f)) {
            problems.Add(ContentSeverity::Error, "range", "the range must be above 0: the lamp lights nothing");
        }
    }

    LocalLight LocalLightComponent::MakePointLight(const Mat4& world) const {
        return {.position = world.TransformPoint({}), .color = _color, .intensity = _intensity, .range = _range};
    }

}  // namespace BECore
