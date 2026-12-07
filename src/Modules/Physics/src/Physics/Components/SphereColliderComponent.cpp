#include "SphereColliderComponent.h"

#include <Generated/SphereColliderComponent.gen.hpp>
#include <Physics/Internal/ColliderShapeBuilder.h>

namespace BECore {

    void SphereColliderComponent::SetRadius(float radius) {
        _radius = radius;
        OnPropertyWritten("radius");
    }

    void SphereColliderComponent::BuildShape(ColliderShapeBuilder& builder) const {
        if (_radius == 0.0f && !builder.HasBox()) {
            builder.RefuseUnfitted("radius");
            return;
        }
        builder.AddCircle(FitRadius(_radius, builder.GetBoxSize()));
    }

}  // namespace BECore
