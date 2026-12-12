#include "PhysicsJointConstraints3D.h"

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Constraints/DistanceConstraint.h>
#include <Jolt/Physics/Constraints/FixedConstraint.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/Constraints/SixDOFConstraint.h>
#include <Jolt/Physics/Constraints/SliderConstraint.h>
// clang-format on
#include <Physics/Jolt/JoltLinearMotor.h>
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

        /// A weld that gives way: what is soft is free with a motor on each axis that pulls back to none, what is not is fixed
        JPH::Ref<JPH::TwoBodyConstraint> MakeSoftWeld(const PhysicsJointFrames3D& frames, const JPH::Quat& toB, JPH::Body& bodyA, JPH::Body& bodyB) {
            using Settings = JPH::SixDOFConstraintSettings;
            Settings settings;
            settings.mSpace = JPH::EConstraintSpace::LocalToBodyCOM;
            settings.mPosition1 = frames.pointA;
            settings.mPosition2 = frames.pointB;
            settings.mAxisX2 = toB * settings.mAxisX1;
            settings.mAxisY2 = toB * settings.mAxisY1;
            for (int i = 0; i < Settings::EAxis::Num; ++i) {
                const Settings::EAxis axis = static_cast<Settings::EAxis>(i);
                const uint8_t soft = i < Settings::EAxis::NumTranslation ? PhysicsJointParts3D::kSoftLinear : PhysicsJointParts3D::kSoftAngular;
                if ((frames.parts & soft) != 0) {
                    settings.MakeFreeAxis(axis);
                } else {
                    settings.MakeFixedAxis(axis);
                }
            }
            return settings.Create(bodyA, bodyB);
        }

        JPH::Ref<JPH::TwoBodyConstraint> MakeDistance(const PhysicsJointFrames3D& frames, JPH::Body& bodyA, JPH::Body& bodyB) {
            JPH::DistanceConstraintSettings settings;
            settings.mSpace = JPH::EConstraintSpace::LocalToBodyCOM;
            settings.mPoint1 = frames.pointA;
            settings.mPoint2 = frames.pointB;
            return settings.Create(bodyA, bodyB);
        }

        JPH::Ref<JPH::TwoBodyConstraint> MakeLinearMotor(const PhysicsJointFrames3D& frames, JPH::Body& bodyA, JPH::Body& bodyB) {
            JoltLinearMotorSettings settings;
            settings.pointA = frames.pointA;
            settings.pointB = frames.pointB;
            return settings.Create(bodyA, bodyB);
        }

        /// Whether the length of a distance joint gives way. As Box2D has it: without the spring, or with a limit of no width, it is a rod
        bool IsSoftDistance(const PhysicsJointValues& values) {
            return values.enableSpring && (!values.enableLimit || values.lower < values.upper);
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

        void DriveDistance(const PhysicsJointConstraints3D& constraints, const PhysicsJointValues& values, float length) {
            if (auto* const held = static_cast<JPH::DistanceConstraint*>(constraints.parts[PhysicsJointConstraints3D::kMain].GetPtr())) {
                held->SetDistance(length, length);
                if (IsSoftDistance(values)) {
                    JPH::SpringSettings& spring = held->GetLimitsSpringSettings();
                    spring.mFrequency = values.hertz;
                    spring.mDamping = values.dampingRatio;
                }
            }
            if (auto* const limit = static_cast<JPH::DistanceConstraint*>(constraints.parts[PhysicsJointConstraints3D::kLimit].GetPtr())) {
                limit->SetDistance(values.lower, values.upper);
            }
            if (auto* const motor = static_cast<JoltLinearMotor*>(constraints.parts[PhysicsJointConstraints3D::kMotor].GetPtr())) {
                motor->SetDrive(values.motorSpeed, values.maxEffort);
            }
        }

        /// Pulls the three axes from @p first of a soft weld back to none with a spring
        void DriveSoftAxes(JPH::SixDOFConstraint& weld, JPH::SixDOFConstraint::EAxis first, float hertz, float dampingRatio) {
            for (int i = first; i < first + 3; ++i) {
                const auto axis = static_cast<JPH::SixDOFConstraint::EAxis>(i);
                SetSpring(weld.GetMotorSettings(axis), hertz, dampingRatio);
                weld.SetMotorState(axis, JPH::EMotorState::Position);
            }
        }

        void DriveWeld(JPH::TwoBodyConstraint& constraint, const PhysicsJointValues& values) {
            // A rigid weld is another constraint and has nothing to drive
            if (values.hertz > 0.0f) {
                DriveSoftAxes(static_cast<JPH::SixDOFConstraint&>(constraint), JPH::SixDOFConstraint::EAxis::TranslationX, values.hertz, values.dampingRatio);
            }
            if (values.angularHertz > 0.0f) {
                DriveSoftAxes(static_cast<JPH::SixDOFConstraint&>(constraint), JPH::SixDOFConstraint::EAxis::RotationX, values.angularHertz, values.angularDampingRatio);
            }
        }

        uint8_t PartsOf(const PhysicsJointValues& values) {
            namespace Parts = PhysicsJointParts3D;
            uint8_t parts = 0;
            if (values.kind == PhysicsJointKind::Weld) {
                parts |= values.hertz > 0.0f ? Parts::kSoftLinear : 0;
                parts |= values.angularHertz > 0.0f ? Parts::kSoftAngular : 0;
            } else if (values.kind == PhysicsJointKind::Distance) {
                if (!IsSoftDistance(values)) {
                    return Parts::kRod;
                }
                // Jolt reads a spring of 0 hertz as a rigid constraint, so there is none to make
                parts |= values.hertz > 0.0f ? Parts::kSpring : 0;
                parts |= values.enableLimit ? Parts::kLimit : 0;
                parts |= values.enableMotor ? Parts::kMotor : 0;
            }
            return parts;
        }

    }  // namespace

    void SetPhysicsJointShape3D(PhysicsJointFrames3D& frames, const PhysicsJointValues& values) {
        frames.parts = PartsOf(values);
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

    void MakePhysicsConstraints3D(PhysicsJointConstraints3D& constraints, const PhysicsJointValues& values, const PhysicsJointFrames3D& frames, const JPH::Quat& reference, JPH::Body& bodyA,
                                  JPH::Body& bodyB) {
        namespace Parts = PhysicsJointParts3D;
        const JPH::Quat toB = reference.Conjugated();
        JPH::Ref<JPH::TwoBodyConstraint>& first = constraints.parts[PhysicsJointConstraints3D::kMain];
        switch (values.kind) {
            case PhysicsJointKind::Revolute:
                first = MakeHinge(frames, toB, bodyA, bodyB);
                break;
            case PhysicsJointKind::Prismatic:
                first = MakeSlider(frames, toB, bodyA, bodyB);
                break;
            case PhysicsJointKind::Weld:
                first = (frames.parts & (Parts::kSoftLinear | Parts::kSoftAngular)) != 0 ? MakeSoftWeld(frames, toB, bodyA, bodyB) : MakeWeld(frames, toB, bodyA, bodyB);
                break;
            case PhysicsJointKind::Distance:
                if ((frames.parts & (Parts::kRod | Parts::kSpring)) != 0) {
                    first = MakeDistance(frames, bodyA, bodyB);
                }
                if ((frames.parts & Parts::kLimit) != 0) {
                    constraints.parts[PhysicsJointConstraints3D::kLimit] = MakeDistance(frames, bodyA, bodyB);
                }
                if ((frames.parts & Parts::kMotor) != 0) {
                    constraints.parts[PhysicsJointConstraints3D::kMotor] = MakeLinearMotor(frames, bodyA, bodyB);
                }
                break;
        }
    }

    void DrivePhysicsConstraints3D(const PhysicsJointConstraints3D& constraints, const PhysicsJointValues& values, float mid, float length) {
        JPH::TwoBodyConstraint* const first = constraints.parts[PhysicsJointConstraints3D::kMain].GetPtr();
        switch (values.kind) {
            case PhysicsJointKind::Revolute:
                DriveHinge(static_cast<JPH::HingeConstraint&>(*first), values, mid);
                break;
            case PhysicsJointKind::Prismatic:
                DriveSlider(static_cast<JPH::SliderConstraint&>(*first), values, mid);
                break;
            case PhysicsJointKind::Distance:
                DriveDistance(constraints, values, length);
                break;
            case PhysicsJointKind::Weld:
                DriveWeld(*first, values);
                break;
        }
    }

}  // namespace BECore
