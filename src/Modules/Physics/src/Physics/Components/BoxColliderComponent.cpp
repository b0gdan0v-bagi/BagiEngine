#include "BoxColliderComponent.h"

#include <Generated/BoxColliderComponent.gen.hpp>
#include <Physics/Internal/ColliderShapeBuilder.h>
#include <Physics/Jolt/ColliderShapeBuilder3D.h>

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

    void BoxColliderComponent::BuildShape(ColliderShapeBuilder3D& builder) const {
        if ((_size.x == 0.0f || _size.y == 0.0f || _size.z == 0.0f) && !builder.HasBox()) {
            builder.RefuseUnfitted("size");
            return;
        }
        builder.AddBox(FitSize3D(_size, builder.GetBoxSize()));
    }

}  // namespace BECore
