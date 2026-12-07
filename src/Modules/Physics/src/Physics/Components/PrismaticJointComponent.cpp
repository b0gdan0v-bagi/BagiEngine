#include "PrismaticJointComponent.h"

#include <Generated/PrismaticJointComponent.gen.hpp>
#include <Physics/Internal/PhysicsJointBuilder.h>

namespace BECore {

    void PrismaticJointComponent::BuildJoint(PhysicsJointBuilder& builder) const {
        builder.AddPrismatic(_axis, {_enableLimit, _lowerTranslation, _upperTranslation}, {_enableMotor, _motorSpeed, _maxMotorForce},
                             {_enableSpring, _springHertz, _springDampingRatio, _targetTranslation});
    }

    void PrismaticJointComponent::SetMotorEnabled(bool enabled) {
        _enableMotor = enabled;
        OnPropertyWritten("enableMotor");
    }

    void PrismaticJointComponent::SetMotorSpeed(float speed) {
        _motorSpeed = speed;
        OnPropertyWritten("motorSpeed");
    }

}  // namespace BECore
