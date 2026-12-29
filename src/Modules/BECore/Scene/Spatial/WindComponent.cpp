#include "WindComponent.h"

#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/Spatial/Camera3DComponent.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <Generated/WindComponent.gen.hpp>
#include <cmath>

namespace BECore {

    void WindComponent::OnAttached() {
        if (Scene* const scene = GetNode().TryGetScene()) {
            _system = &scene->GetOrMakeSystem<SceneSpatialSystem>();
            _system->AddWind(*this, {});
        }
    }

    void WindComponent::OnDetached() {
        if (_system != nullptr) {
            _system->RemoveWind(*this, {});
            _system = nullptr;
        }
    }

    void WindComponent::ReportProblems(const SceneNode& /*node*/, ComponentProblems& problems) const {
        if (!std::isfinite(_yawDegrees)) {
            problems.Add(ContentSeverity::Error, "yawDegrees", "the yaw must be a number");
        }
        problems.RequireNotNegative(_strength, "strength", "the strength");
        problems.RequireNotNegative(_gusts, "gusts", "the gusts");
        problems.RequirePositive(_gustSize, "gustSize", "the gust size");
        problems.RequireNotNegative(_gustSpeed, "gustSpeed", "the speed of the gusts");
        problems.RequireNotNegative(_swayFrequency, "swayFrequency", "the sway frequency");
    }

    Wind3D WindComponent::MakeWind(double time) const {
        return {.yawRadians = _yawDegrees * Camera3DComponent::kRadiansPerDegree,
                .strength = _strength,
                .gusts = _gusts,
                .gustSize = _gustSize,
                .gustSpeed = _gustSpeed,
                .swayFrequency = _swayFrequency,
                .time = time};
    }

}  // namespace BECore
