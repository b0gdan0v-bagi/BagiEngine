#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/Spatial/Camera3DComponent.h>
#include <BECore/Scene/Spatial/LocalLightComponent.h>

namespace BECore {

    /// A lamp that shines in a cone from its node's place, along the node's -Z
    class SpotLightComponent : public LocalLightComponent {
        BE_CLASS(SpotLightComponent, ICON = flashlight, CATEGORY = render)
    public:
        SpotLightComponent() = default;
        ~SpotLightComponent() override = default;

        void ReportProblems(const SceneNode& node, ComponentProblems& problems) const override;
        [[nodiscard]] LocalLight MakeLight() const override;

        /// Full angle of the cone in degrees, between 0 and 180: full light within it
        BE_REFLECT_FIELD float _innerAngle = SpotCone::kDefaultInnerAngleRadians / Camera3DComponent::kRadiansPerDegree;
        /// Full angle of the cone in degrees, between 0 and 180: no light past it
        BE_REFLECT_FIELD float _outerAngle = SpotCone::kDefaultOuterAngleRadians / Camera3DComponent::kRadiansPerDegree;
    };

}  // namespace BECore
