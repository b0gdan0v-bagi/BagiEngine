#include "PointLightComponent.h"

#include <BECore/Scene/Spatial/SpatialWorld.h>
#include <Generated/PointLightComponent.gen.hpp>

namespace BECore {

    LocalLight PointLightComponent::MakeLight() const {
        return MakePointLight(GetSpatialWorld(GetNode()));
    }

}  // namespace BECore
