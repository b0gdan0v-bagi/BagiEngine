#include "MeshColliderComponent.h"

#include <BECore/Scene/ComponentProblems.h>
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

    void MeshColliderComponent::ReportProblems(const SceneNode& node, ComponentProblems& problems) const {
        ModelColliderComponent::ReportProblems(node, problems);
        // Set means other than the value a new collider starts with
        const MeshColliderComponent untouched;
        if (GetDensity() != untouched.GetDensity()) {
            problems.Add(ContentSeverity::Warning, "density", "'density' does not apply to a mesh, which has no mass");
        }
    }

}  // namespace BECore
