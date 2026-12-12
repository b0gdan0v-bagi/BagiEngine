#pragma once

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Constraints/ConstraintPart/AxisConstraintPart.h>
#include <Jolt/Physics/Constraints/TwoBodyConstraint.h>
// clang-format on

/**
 * @file JoltLinearMotor.h
 * @brief A constraint of the engine's own, since Jolt's distance constraint has no motor: it drives the distance of two points at a speed with at most
 * a force
 */

namespace BECore {

    class JoltLinearMotorSettings final : public JPH::TwoBodyConstraintSettings {
    public:
        [[nodiscard]] JPH::TwoBodyConstraint* Create(JPH::Body& bodyA, JPH::Body& bodyB) const override;

        JPH::Vec3 pointA = JPH::Vec3::sZero();  // from the centre of mass of body A, in its space, in metres
        JPH::Vec3 pointB = JPH::Vec3::sZero();  // the same of body B
        float speed = 0.0f;                     // of the distance, in metres per second: positive moves the points apart
        float maxForce = 0.0f;                  // in newtons
    };

    /// While the two points meet there is no way to push along and it does nothing
    class JoltLinearMotor final : public JPH::TwoBodyConstraint {
    public:
        JoltLinearMotor(JPH::Body& bodyA, JPH::Body& bodyB, const JoltLinearMotorSettings& settings);

        /// Keeps the warm start; see JoltLinearMotorSettings
        void SetDrive(float speed, float maxForce) {
            _speed = speed;
            _maxForce = maxForce;
        }

        JPH::EConstraintSubType GetSubType() const override {
            return JPH::EConstraintSubType::User1;
        }
        void NotifyShapeChanged(const JPH::BodyID& body, JPH::Vec3Arg deltaCentreOfMass) override;
        void SetupVelocityConstraint(float deltaTime) override;
        void ResetWarmStart() override;
        void WarmStartVelocityConstraint(float warmStartImpulseRatio) override;
        bool SolveVelocityConstraint(float deltaTime) override;
        bool SolvePositionConstraint(float deltaTime, float baumgarte) override;
#ifdef JPH_DEBUG_RENDERER
        void DrawConstraint(JPH::DebugRenderer* renderer) const override;
#endif
        void SaveState(JPH::StateRecorder& stream) const override;
        void RestoreState(JPH::StateRecorder& stream) override;
        JPH::Ref<JPH::ConstraintSettings> GetConstraintSettings() const override;
        JPH::Mat44 GetConstraintToBody1Matrix() const override {
            return JPH::Mat44::sTranslation(_pointA);
        }
        JPH::Mat44 GetConstraintToBody2Matrix() const override {
            return JPH::Mat44::sTranslation(_pointB);
        }

    private:
        JPH::Vec3 _pointA;
        JPH::Vec3 _pointB;
        float _speed;
        float _maxForce;
        JPH::Vec3 _direction = JPH::Vec3::sAxisY();  // from point A to point B in the world, as the step set out
        JPH::AxisConstraintPart _axis;
    };

}  // namespace BECore
