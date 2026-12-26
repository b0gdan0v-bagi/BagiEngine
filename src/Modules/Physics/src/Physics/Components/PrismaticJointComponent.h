#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <Physics/Components/JointComponent.h>
#include <Physics/PhysicsVec3.h>

namespace BECore {

    /**
     * @brief A slider: body B moves along the axis of body A and does not turn against it
     *
     * `axis` is a direction in the space of the node of body A, scaled with that node, so a mirrored node mirrors its slider. 2D reads x and y of
     * it, and the default is along Z: **a 2D slider has to set its axis**, or there is no joint.
     * The translation is how far anchor B is from anchor A along the axis. Lengths are in scene units, the motor speed in units per second, its force
     * in newtons. The spring pulls towards `targetTranslation`.
     * 3D reads all of `axis`, so there the default slides along Z. A 3D slider has one motor: with `enableMotor` on, the spring is ignored.
     */
    class PrismaticJointComponent : public JointComponent {
        BE_CLASS(PrismaticJointComponent, ICON = move - 3d, CATEGORY = physics)
    public:
        PrismaticJointComponent() = default;
        ~PrismaticJointComponent() override = default;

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
        BE_REFLECT_FIELD float _lowerTranslation = 0.0f;
        BE_REFLECT_FIELD float _upperTranslation = 0.0f;
        BE_REFLECT_FIELD bool _enableMotor = false;
        BE_REFLECT_FIELD float _motorSpeed = 0.0f;
        BE_REFLECT_FIELD float _maxMotorForce = 0.0f;
        BE_REFLECT_FIELD bool _enableSpring = false;
        BE_REFLECT_FIELD float _springHertz = 0.0f;
        BE_REFLECT_FIELD float _springDampingRatio = 0.0f;
        BE_REFLECT_FIELD float _targetTranslation = 0.0f;
    };

}  // namespace BECore
