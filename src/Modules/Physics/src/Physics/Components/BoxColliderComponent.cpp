#include "BoxColliderComponent.h"

#include <Generated/BoxColliderComponent.gen.hpp>
#include <Physics/Internal/ColliderShapeBuilder.h>

namespace BECore {

    void BoxColliderComponent::BuildShape(ColliderShapeBuilder& builder) const {
        if ((_size.x == 0.0f || _size.y == 0.0f) && !builder.HasBox()) {
            builder.RefuseUnfitted("size");
            return;
        }
        const Vec2 box = builder.GetBoxSize();
        builder.AddBox({_size.x != 0.0f ? _size.x : box.x, _size.y != 0.0f ? _size.y : box.y});
    }

}  // namespace BECore
