#include "JoltLinearMotor.h"

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/StateRecorder.h>
#ifdef JPH_DEBUG_RENDERER
#include <Jolt/Renderer/DebugRenderer.h>
#endif
// clang-format on

namespace BECore {

    JPH::TwoBodyConstraint* JoltLinearMotorSettings::Create(JPH::Body& bodyA, JPH::Body& bodyB) const {
        return new JoltLinearMotor(bodyA, bodyB, *this);
    }

    JoltLinearMotor::JoltLinearMotor(JPH::Body& bodyA, JPH::Body& bodyB, const JoltLinearMotorSettings& settings)
        : JPH::TwoBodyConstraint(bodyA, bodyB, settings), _pointA(settings.pointA), _pointB(settings.pointB), _speed(settings.speed), _maxForce(settings.maxForce) {}

    void JoltLinearMotor::NotifyShapeChanged(const JPH::BodyID& body, JPH::Vec3Arg deltaCentreOfMass) {
        if (mBody1->GetID() == body) {
            _pointA -= deltaCentreOfMass;
        } else if (mBody2->GetID() == body) {
            _pointB -= deltaCentreOfMass;
        }
    }

    void JoltLinearMotor::SetupVelocityConstraint(float) {
        const JPH::RVec3 worldA = mBody1->GetCenterOfMassTransform() * _pointA;
        const JPH::RVec3 worldB = mBody2->GetCenterOfMassTransform() * _pointB;
        const JPH::Vec3 between(worldB - worldA);
        const float length = between.Length();
        if (!(length > 0.0f)) {
            _axis.Deactivate();
            return;
        }
        _direction = between / length;
        const JPH::Vec3 armA(worldB - mBody1->GetCenterOfMassPosition());
        const JPH::Vec3 armB(worldB - mBody2->GetCenterOfMassPosition());
        // The bias is what the distance is to shrink by
        _axis.CalculateConstraintProperties(*mBody1, armA, *mBody2, armB, _direction, -_speed);
    }

    void JoltLinearMotor::ResetWarmStart() {
        _axis.Deactivate();
    }

    void JoltLinearMotor::WarmStartVelocityConstraint(float warmStartImpulseRatio) {
        _axis.WarmStart(*mBody1, *mBody2, _direction, warmStartImpulseRatio);
    }

    bool JoltLinearMotor::SolveVelocityConstraint(float deltaTime) {
        if (!_axis.IsActive()) {
            return false;
        }
        const float most = deltaTime * _maxForce;
        return _axis.SolveVelocityConstraint(*mBody1, *mBody2, _direction, -most, most);
    }

    bool JoltLinearMotor::SolvePositionConstraint(float, float) {
        return false;
    }

#ifdef JPH_DEBUG_RENDERER
    void JoltLinearMotor::DrawConstraint(JPH::DebugRenderer* renderer) const {
        const JPH::RVec3 worldA = mBody1->GetCenterOfMassTransform() * _pointA;
        const JPH::RVec3 worldB = mBody2->GetCenterOfMassTransform() * _pointB;
        renderer->DrawLine(worldA, worldB, JPH::Color::sOrange);
    }
#endif

    void JoltLinearMotor::SaveState(JPH::StateRecorder& stream) const {
        JPH::TwoBodyConstraint::SaveState(stream);
        _axis.SaveState(stream);
        stream.Write(_direction);
    }

    void JoltLinearMotor::RestoreState(JPH::StateRecorder& stream) {
        JPH::TwoBodyConstraint::RestoreState(stream);
        _axis.RestoreState(stream);
        stream.Read(_direction);
    }

    JPH::Ref<JPH::ConstraintSettings> JoltLinearMotor::GetConstraintSettings() const {
        JoltLinearMotorSettings* const settings = new JoltLinearMotorSettings;
        ToConstraintSettings(*settings);
        settings->pointA = _pointA;
        settings->pointB = _pointB;
        settings->speed = _speed;
        settings->maxForce = _maxForce;
        return settings;
    }

}  // namespace BECore
