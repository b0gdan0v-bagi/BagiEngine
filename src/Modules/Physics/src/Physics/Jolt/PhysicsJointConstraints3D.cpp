#include "PhysicsJointConstraints3D.h"

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Constraints/FixedConstraint.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/Constraints/SliderConstraint.h>
// clang-format on
#include <cfloat>

namespace BECore {

    namespace {

        /// The least limit to each side of the middle, in radians or metres: Jolt asserts on a range of no width as it makes a constraint
        constexpr float kLeastHalfRange = 1.0e-4f;

        // Every frame of body B is that of body A seen through the reference, so the constraint counts from there and not from how the bodies stand now

        JPH::Ref<JPH::TwoBodyConstraint> MakeWeld(const PhysicsJointFrames3D& frames, const JPH::Quat& toB, JPH::Body& bodyA, JPH::Body& bodyB) {
            JPH::FixedConstraintSettings settings;
            settings.mSpace = JPH::EConstraintSpace::LocalToBodyCOM;
            settings.mPoint1 = frames.pointA;
            settings.mPoint2 = frames.pointB;
            settings.mAxisX2 = toB * settings.mAxisX1;
            settings.mAxisY2 = toB * settings.mAxisY1;
            return settings.Create(bodyA, bodyB);
        }

        JPH::Ref<JPH::TwoBodyConstraint> MakeHinge(const PhysicsJointFrames3D& frames, const JPH::Quat& toB, JPH::Body& bodyA, JPH::Body& bodyB) {
            JPH::HingeConstraintSettings settings;
            settings.mSpace = JPH::EConstraintSpace::LocalToBodyCOM;
            settings.mPoint1 = frames.pointA;
            settings.mPoint2 = frames.pointB;
            settings.mHingeAxis1 = frames.axis;
            settings.mNormalAxis1 = frames.axis.GetNormalizedPerpendicular();
            settings.mHingeAxis2 = toB * settings.mHingeAxis1;
            // Turned back by the middle of the range, so that the angle of the constraint is 0 there
            settings.mNormalAxis2 = toB * (JPH::Quat::sRotation(frames.axis, -frames.mid) * settings.mNormalAxis1);
            settings.mLimitsMin = -frames.halfRange;
            settings.mLimitsMax = frames.halfRange;
            return settings.Create(bodyA, bodyB);
        }

        JPH::Ref<JPH::TwoBodyConstraint> MakeSlider(const PhysicsJointFrames3D& frames, const JPH::Quat& toB, JPH::Body& bodyA, JPH::Body& bodyB) {
            JPH::SliderConstraintSettings settings;
            settings.mSpace = JPH::EConstraintSpace::LocalToBodyCOM;
            // Moved along the axis by the middle of the range, so that the position of the constraint is 0 there
            settings.mPoint1 = frames.pointA + frames.axis * frames.mid;
            settings.mPoint2 = frames.pointB;
            settings.mSliderAxis1 = frames.axis;
            settings.mNormalAxis1 = frames.axis.GetNormalizedPerpendicular();
            settings.mSliderAxis2 = toB * settings.mSliderAxis1;
            settings.mNormalAxis2 = toB * settings.mNormalAxis1;
            settings.mLimitsMin = -frames.halfRange;
            settings.mLimitsMax = frames.halfRange;
            return settings.Create(bodyA, bodyB);
        }

        /// What the one motor of a constraint does
        struct JointDrive {
            JPH::EMotorState state = JPH::EMotorState::Off;
            float effort = FLT_MAX;  // the torque or the force it has at most: a spring has no bound
        };

        JointDrive DriveOf(const PhysicsJointValues& values) {
            if (values.enableMotor) {
                return {JPH::EMotorState::Velocity, values.maxEffort};
            }
            // A spring of 0 hertz pulls nothing: Jolt leaves a position motor with no stiffness alone
            return {values.enableSpring ? JPH::EMotorState::Position : JPH::EMotorState::Off};
        }

        void SetSpring(JPH::MotorSettings& motor, float hertz, float dampingRatio) {
            motor.mSpringSettings.mFrequency = hertz;
            motor.mSpringSettings.mDamping = dampingRatio;
        }

        void DriveHinge(JPH::HingeConstraint& hinge, const PhysicsJointValues& values, float mid) {
            const JointDrive drive = DriveOf(values);
            JPH::MotorSettings& motor = hinge.GetMotorSettings();
            SetSpring(motor, values.hertz, values.dampingRatio);
            motor.SetTorqueLimit(drive.effort);
            hinge.SetTargetAngularVelocity(values.motorSpeed);
            hinge.SetTargetAngle(values.target - mid);
            hinge.SetMotorState(drive.state);
        }

        void DriveSlider(JPH::SliderConstraint& slider, const PhysicsJointValues& values, float mid) {
            const JointDrive drive = DriveOf(values);
            JPH::MotorSettings& motor = slider.GetMotorSettings();
            SetSpring(motor, values.hertz, values.dampingRatio);
            motor.SetForceLimit(drive.effort);
            slider.SetTargetVelocity(values.motorSpeed);
            slider.SetTargetPosition(values.target - mid);
            slider.SetMotorState(drive.state);
        }

    }  // namespace

    void SetPhysicsJointRange3D(PhysicsJointFrames3D& frames, const PhysicsJointValues& values) {
        if (values.kind != PhysicsJointKind::Revolute && values.kind != PhysicsJointKind::Prismatic) {
            return;
        }
        if (!values.enableLimit) {
            // Exactly what Jolt reads as no limit
            frames.halfRange = values.kind == PhysicsJointKind::Revolute ? JPH::JPH_PI : FLT_MAX;
            return;
        }
        frames.mid = 0.5f * (values.lower + values.upper);
        frames.halfRange = eastl::max(0.5f * (values.upper - values.lower), kLeastHalfRange);
    }

    JPH::Ref<JPH::TwoBodyConstraint> MakePhysicsConstraint3D(const PhysicsJointValues& values, const PhysicsJointFrames3D& frames, const JPH::Quat& reference, JPH::Body& bodyA, JPH::Body& bodyB) {
        const JPH::Quat toB = reference.Conjugated();
        switch (values.kind) {
            case PhysicsJointKind::Revolute:
                return MakeHinge(frames, toB, bodyA, bodyB);
            case PhysicsJointKind::Prismatic:
                return MakeSlider(frames, toB, bodyA, bodyB);
            case PhysicsJointKind::Weld:
                return MakeWeld(frames, toB, bodyA, bodyB);
            case PhysicsJointKind::Distance:
                break;
        }
        return nullptr;
    }

    void DrivePhysicsConstraint3D(JPH::TwoBodyConstraint& constraint, const PhysicsJointValues& values, float mid) {
        switch (values.kind) {
            case PhysicsJointKind::Revolute:
                DriveHinge(static_cast<JPH::HingeConstraint&>(constraint), values, mid);
                break;
            case PhysicsJointKind::Prismatic:
                DriveSlider(static_cast<JPH::SliderConstraint&>(constraint), values, mid);
                break;
            case PhysicsJointKind::Distance:
            case PhysicsJointKind::Weld:
                break;
        }
    }

}  // namespace BECore
