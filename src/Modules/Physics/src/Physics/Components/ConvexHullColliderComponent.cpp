#include "ConvexHullColliderComponent.h"

#include <Generated/ConvexHullColliderComponent.gen.hpp>
#include <Physics/Jolt/ColliderShapeBuilder3D.h>

namespace BECore {

    void ConvexHullColliderComponent::BuildShape(ColliderShapeBuilder3D& builder) const {
        builder.AddConvexHull();
    }

}  // namespace BECore
