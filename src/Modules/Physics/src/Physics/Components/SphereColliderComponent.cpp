#include "SphereColliderComponent.h"

#include <Generated/SphereColliderComponent.gen.hpp>
#include <Physics/Internal/ColliderShapeBuilder.h>
#include <Physics/Jolt/ColliderShapeBuilder3D.h>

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

    void SphereColliderComponent::BuildShape(ColliderShapeBuilder3D& builder) const {
        if (_radius == 0.0f && !builder.HasBox()) {
            builder.RefuseUnfitted("radius");
            return;
        }
        builder.AddSphere(FitRadius(_radius, builder.GetBoxSize()));
    }

}  // namespace BECore
