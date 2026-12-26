#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <Physics/Components/JointComponent.h>
#include <Physics/PhysicsVec3.h>

namespace BECore {

    /**
     * @brief A hinge: the two anchors stay together and the bodies turn about them
     *
     * The angle is that of body B against body A, 0 as the joint is made, and grows clockwise on screen. 2D reads the sign of `axis.z` alone: an
     * axis against Z mirrors the limits, the target and the motor speed. Angles are in degrees, the motor speed is in radians per second, its torque in
     * newton metres. The limits stop short of half a turn to each side. The spring pulls towards `targetAngle`.
     * 3D turns about the whole `axis`, a direction in the space of the node of body A, right-handed, and mirrors nothing. A 3D hinge has one motor:
     * with `enableMotor` on, the spring is ignored.
     */
    class RevoluteJointComponent : public JointComponent {
        BE_CLASS(RevoluteJointComponent, ICON = rotate - cw, CATEGORY = physics)
    public:
        RevoluteJointComponent() = default;
        ~RevoluteJointComponent() override = default;

        void BuildJoint(PhysicsJointBuilder& builder) const override;

        BE_CPP_ONLY("a script reads the field enableMotor") [[nodiscard]] bool IsMotorEnabled() const {
            return _enableMotor;
        }
        BE_CPP_ONLY("a script writes the field enableMotor") void SetMotorEnabled(bool enabled);

        BE_CPP_ONLY("a script reads the field motorSpeed") [[nodiscard]] float GetMotorSpeed() const {
            return _motorSpeed;
        }
        BE_CPP_ONLY("a script writes the field motorSpeed") void SetMotorSpeed(float speed);

    private:
        BE_REFLECT_FIELD PhysicsVec3 _axis{0.0f, 0.0f, 1.0f};
        BE_REFLECT_FIELD bool _enableLimit = false;
        BE_REFLECT_FIELD float _lowerAngle = 0.0f;
        BE_REFLECT_FIELD float _upperAngle = 0.0f;
        BE_REFLECT_FIELD bool _enableMotor = false;
        BE_REFLECT_FIELD float _motorSpeed = 0.0f;
        BE_REFLECT_FIELD float _maxMotorTorque = 0.0f;
        BE_REFLECT_FIELD bool _enableSpring = false;
        BE_REFLECT_FIELD float _springHertz = 0.0f;
        BE_REFLECT_FIELD float _springDampingRatio = 0.0f;
        BE_REFLECT_FIELD float _targetAngle = 0.0f;
    };

}  // namespace BECore
