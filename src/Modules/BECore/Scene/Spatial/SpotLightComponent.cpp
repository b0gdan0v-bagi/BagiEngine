#include "SpotLightComponent.h"

#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/Spatial/SpatialWorld.h>
#include <Generated/SpotLightComponent.gen.hpp>

namespace BECore {

    namespace {

        constexpr Vec3 kLightAxis{0.0f, 0.0f, -1.0f};
        constexpr float kAngleLimitDegrees = 180.0f;

        bool IsConeAngle(float degrees) {
            return degrees > 0.0f && degrees < kAngleLimitDegrees;
        }

    }  // namespace

    void SpotLightComponent::ReportProblems(const SceneNode& node, ComponentProblems& problems) const {
        LocalLightComponent::ReportProblems(node, problems);
        if (!IsConeAngle(_innerAngle)) {
            problems.Add(ContentSeverity::Error, "innerAngle", "the angle of a cone must be above 0 and below 180 degrees");
        }
        if (!IsConeAngle(_outerAngle)) {
            problems.Add(ContentSeverity::Error, "outerAngle", "the angle of a cone must be above 0 and below 180 degrees");
        }
        if (_innerAngle > _outerAngle) {
            problems.Add(ContentSeverity::Warning, "innerAngle", "the inner angle is above the outer one: the cone has a hard edge at the outer angle");
        }
    }

    LocalLight SpotLightComponent::MakeLight() const {
        const Mat4 world = GetSpatialWorld(GetNode());
        LocalLight light = MakePointLight(world);
        light.cone = SpotCone{GetSpatialDirection(world, kLightAxis), _innerAngle * Camera3DComponent::kRadiansPerDegree, _outerAngle * Camera3DComponent::kRadiansPerDegree};
        return light;
    }

}  // namespace BECore
