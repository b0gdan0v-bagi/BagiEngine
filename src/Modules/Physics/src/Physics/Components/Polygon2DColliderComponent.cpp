#include "Polygon2DColliderComponent.h"

#include <Generated/Polygon2DColliderComponent.gen.hpp>
#include <Physics/Internal/ColliderShapeBuilder.h>

namespace BECore {

    void Polygon2DColliderComponent::BuildShape(ColliderShapeBuilder& builder) const {
        builder.AddPolygon(GetPoints());
    }

}  // namespace BECore
