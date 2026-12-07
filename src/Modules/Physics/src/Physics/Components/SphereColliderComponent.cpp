#include "SphereColliderComponent.h"

#include <Generated/SphereColliderComponent.gen.hpp>
#include <Physics/Internal/ColliderShapeBuilder.h>

namespace BECore {

    void SphereColliderComponent::BuildShape(ColliderShapeBuilder& builder) const {
        if (_radius == 0.0f && !builder.HasBox()) {
            builder.RefuseUnfitted("radius");
            return;
        }
        const Vec2 box = builder.GetBoxSize();
        builder.AddCircle(_radius != 0.0f ? _radius : 0.5f * eastl::min(box.x, box.y));
    }

}  // namespace BECore
