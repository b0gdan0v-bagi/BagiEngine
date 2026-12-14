#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/Spatial/LocalLightComponent.h>

namespace BECore {

    /// A lamp that shines to every side from its node's place
    class PointLightComponent : public LocalLightComponent {
        BE_CLASS(PointLightComponent, ICON = lightbulb, CATEGORY = render)
    public:
        PointLightComponent() = default;
        ~PointLightComponent() override = default;

        [[nodiscard]] LocalLight MakeLight() const override;
    };

}  // namespace BECore
