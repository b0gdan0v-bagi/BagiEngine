#include "RevoluteJointComponent.h"

#include <Generated/RevoluteJointComponent.gen.hpp>
#include <Physics/Internal/PhysicsJointBuilder.h>

namespace BECore {

    void RevoluteJointComponent::BuildJoint(PhysicsJointBuilder& builder) const {
        builder.AddRevolute(_axis, {_enableLimit, _lowerAngle, _upperAngle}, {_enableMotor, _motorSpeed, _maxMotorTorque}, {_enableSpring, _springHertz, _springDampingRatio, _targetAngle});
    }

    void RevoluteJointComponent::SetMotorEnabled(bool enabled) {
        _enableMotor = enabled;
        OnPropertyWritten("enableMotor");
    }

    void RevoluteJointComponent::SetMotorSpeed(float speed) {
        _motorSpeed = speed;
        OnPropertyWritten("motorSpeed");
    }

}  // namespace BECore
