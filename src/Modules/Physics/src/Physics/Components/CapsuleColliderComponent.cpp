#include "CapsuleColliderComponent.h"

#include <Generated/CapsuleColliderComponent.gen.hpp>
#include <Physics/Internal/ColliderShapeBuilder.h>

namespace BECore {

    void CapsuleColliderComponent::BuildShape(ColliderShapeBuilder& builder) const {
        const bool intoTheScene = _axis == CapsuleAxis::Z;
        if (!builder.HasBox() && (_radius == 0.0f || (!intoTheScene && _height == 0.0f))) {
            builder.RefuseUnfitted(_radius == 0.0f ? "radius" : "height");
            return;
        }
        const Vec2 box = builder.GetBoxSize();
        const float along = _axis == CapsuleAxis::X ? box.x : box.y;
        const float across = intoTheScene ? eastl::min(box.x, box.y) : (_axis == CapsuleAxis::X ? box.y : box.x);
        builder.AddCapsule(_radius != 0.0f ? _radius : 0.5f * across, _height != 0.0f ? _height : along, _axis);
    }

}  // namespace BECore
