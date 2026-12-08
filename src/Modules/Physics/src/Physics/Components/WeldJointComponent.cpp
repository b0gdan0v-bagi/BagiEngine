#include "WeldJointComponent.h"

#include <Generated/WeldJointComponent.gen.hpp>
#include <Physics/Internal/PhysicsJointBuilder.h>

namespace BECore {

    void WeldJointComponent::BuildJoint(PhysicsJointBuilder& builder) const {
        builder.AddWeld({_linearHertz, _linearDampingRatio}, {_angularHertz, _angularDampingRatio});
    }

}  // namespace BECore
