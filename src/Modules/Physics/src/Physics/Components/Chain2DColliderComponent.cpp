#include "Chain2DColliderComponent.h"

#include <BECore/Scene/ComponentProblems.h>
#include <Generated/Chain2DColliderComponent.gen.hpp>
#include <Physics/Internal/ColliderShapeBuilder.h>

namespace BECore {

    void Chain2DColliderComponent::BuildShape(ColliderShapeBuilder& builder) const {
        builder.AddChain(GetPoints(), _loop);
    }

    void Chain2DColliderComponent::ReportProblems(const SceneNode& node, ComponentProblems& problems) const {
        ColliderComponent::ReportProblems(node, problems);
        // Set means other than the value a new collider starts with
        const Chain2DColliderComponent untouched;
        if (GetDensity() != untouched.GetDensity()) {
            problems.Add(ContentSeverity::Warning, "density", "'density' does not apply to a chain, a 2D shape without mass that a 3D world cannot take");
        }
        if (IsSensor()) {
            problems.Add(ContentSeverity::Warning, "sensor", "'sensor' does not apply to a chain, a 2D shape that a 3D world cannot take: it is solid");
        }
    }

}  // namespace BECore
