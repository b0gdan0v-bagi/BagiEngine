#include "MeshColliderComponent.h"

#include <Generated/MeshColliderComponent.gen.hpp>
#include <Physics/Jolt/ColliderShapeBuilder3D.h>

namespace BECore {

    void MeshColliderComponent::BuildShape(ColliderShapeBuilder3D& builder) const {
        if (IsSensor()) {
            builder.RefuseMeshSensor();
            return;
        }
        builder.AddMesh();
    }

}  // namespace BECore
