#include "DistanceJointComponent.h"

#include <Generated/DistanceJointComponent.gen.hpp>
#include <Physics/Internal/PhysicsJointBuilder.h>

namespace BECore {

    void DistanceJointComponent::BuildJoint(PhysicsJointBuilder& builder) const {
        builder.AddDistance(_length, {_enableLimit, _minLength, _maxLength}, {_enableMotor, _motorSpeed, _maxMotorForce}, {_enableSpring, _springHertz, _springDampingRatio});
    }

    void DistanceJointComponent::SetLength(float length) {
        _length = length;
        OnPropertyWritten("length");
    }

    void DistanceJointComponent::SetMotorEnabled(bool enabled) {
        _enableMotor = enabled;
        OnPropertyWritten("enableMotor");
    }

    void DistanceJointComponent::SetMotorSpeed(float speed) {
        _motorSpeed = speed;
        OnPropertyWritten("motorSpeed");
    }

}  // namespace BECore
