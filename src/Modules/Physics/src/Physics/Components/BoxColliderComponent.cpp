#include "BoxColliderComponent.h"

#include <Generated/BoxColliderComponent.gen.hpp>
#include <Physics/Internal/ColliderShapeBuilder.h>

namespace BECore {

    void BoxColliderComponent::SetSize(const Vec3& size) {
        _size = size;
        OnPropertyWritten("size");
    }

    void BoxColliderComponent::BuildShape(ColliderShapeBuilder& builder) const {
        if ((_size.x == 0.0f || _size.y == 0.0f) && !builder.HasBox()) {
            builder.RefuseUnfitted("size");
            return;
        }
        builder.AddBox(FitSize(_size, builder.GetBoxSize()));
    }

}  // namespace BECore
