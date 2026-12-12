#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <Physics/Components/JointComponent.h>

namespace BECore {

    /**
     * @brief A rod, a spring or a rope: the two anchors stay a length apart, and each body turns freely about its own
     *
     * A `length` of 0 is the distance of the anchors as the joint is made. Lengths are in scene units, the motor speed in units per second, its
     * force in newtons. **Without `enableSpring` the joint is rigid and its limit and motor do nothing.** With it the spring pulls towards the
     * length, and a `springHertz` of 0 pulls nothing: a rope is that with a limit. A `maxLength` of 0 is no upper bound.
     *
     * The 3D world means the same, but its limit catches only a body that has reached a bound: a fast one is past it for a step.
     */
    class DistanceJointComponent : public JointComponent {
        BE_CLASS(DistanceJointComponent, ICON = ruler, CATEGORY = physics)
    public:
        DistanceJointComponent() = default;
        ~DistanceJointComponent() override = default;

        void BuildJoint(PhysicsJointBuilder& builder) const override;

        [[nodiscard]] float GetLength() const {
            return _length;
        }
        void SetLength(float length);

        [[nodiscard]] bool IsMotorEnabled() const {
            return _enableMotor;
        }
        void SetMotorEnabled(bool enabled);

        [[nodiscard]] float GetMotorSpeed() const {
            return _motorSpeed;
        }
        void SetMotorSpeed(float speed);

    private:
        BE_REFLECT_FIELD float _length = 0.0f;
        BE_REFLECT_FIELD bool _enableSpring = false;
        BE_REFLECT_FIELD float _springHertz = 0.0f;
        BE_REFLECT_FIELD float _springDampingRatio = 0.0f;
        BE_REFLECT_FIELD bool _enableLimit = false;
        BE_REFLECT_FIELD float _minLength = 0.0f;
        BE_REFLECT_FIELD float _maxLength = 0.0f;
        BE_REFLECT_FIELD bool _enableMotor = false;
        BE_REFLECT_FIELD float _motorSpeed = 0.0f;
        BE_REFLECT_FIELD float _maxMotorForce = 0.0f;
    };

}  // namespace BECore
