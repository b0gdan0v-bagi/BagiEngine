#include "CapsuleColliderComponent.h"

#include <Generated/CapsuleColliderComponent.gen.hpp>
#include <Physics/Internal/ColliderShapeBuilder.h>
#include <Physics/Jolt/ColliderShapeBuilder3D.h>

namespace BECore {

    void CapsuleColliderComponent::SetRadius(float radius) {
        _radius = radius;
        OnPropertyWritten("radius");
    }

    void CapsuleColliderComponent::SetHeight(float height) {
        _height = height;
        OnPropertyWritten("height");
    }

    void CapsuleColliderComponent::BuildShape(ColliderShapeBuilder& builder) const {
        const bool intoTheScene = _axis == CapsuleAxis::Z;
        if (!builder.HasBox() && (_radius == 0.0f || (!intoTheScene && _height == 0.0f))) {
            builder.RefuseUnfitted(_radius == 0.0f ? "radius" : "height");
            return;
        }
        const Vec2 box = builder.GetBoxSize();
        builder.AddCapsule(FitRadius(_radius, _axis, box), FitHeight(_height, _axis, box), _axis);
    }

    void CapsuleColliderComponent::BuildShape(ColliderShapeBuilder3D& builder) const {
        if (!builder.HasBox() && (_radius == 0.0f || _height == 0.0f)) {
            builder.RefuseUnfitted(_radius == 0.0f ? "radius" : "height");
            return;
        }
        const Vec2 box = builder.GetBoxSize();
        builder.AddCapsule(FitRadius3D(_radius, box), FitHeight3D(_height, _axis, box), _axis);
    }

}  // namespace BECore
