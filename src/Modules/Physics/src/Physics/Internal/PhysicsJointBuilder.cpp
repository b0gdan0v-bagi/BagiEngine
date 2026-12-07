#include "PhysicsJointBuilder.h"

#include <Physics/Internal/ColliderShapeBuilder.h>
#include <Physics/Internal/PhysicsRules.h>
#include <cmath>

namespace BECore {

    namespace {

        constexpr float kRadiansPerDegree = B2_PI / 180.0f;

        /// Takes the two bounds of a limit, each already in range, as the lower and the upper one
        void OrderLimit(float& lower, float& upper, StringView lowerField, StringView upperField, ComponentProblems& problems) {
            if (lower > upper) {
                problems.Add(ContentSeverity::Error, upperField, Format("'{}' is {}, below '{}' of {}: the two are taken the other way round", upperField, upper, lowerField, lower));
                eastl::swap(lower, upper);
            }
        }

    }  // namespace

    void PhysicsJointBuilder::AddRevolute(const Vec3& axis, const PhysicsJointLimit& limit, const PhysicsJointMotor& motor, const PhysicsJointSpring& spring) {
        _values = {};
        _values.kind = PhysicsJointKind::Revolute;
        _values.badAxis = !(axis.z > 0.0f || axis.z < 0.0f);
        const float sense = axis.z < 0.0f ? -1.0f : 1.0f;

        constexpr float kMostLimit = PhysicsLimits::kMaxLimitDegrees;
        float lower = CheckPhysicsValue(limit.lower, -kMostLimit, kMostLimit, 0.0f, "lowerAngle", _problems);
        float upper = CheckPhysicsValue(limit.upper, -kMostLimit, kMostLimit, 0.0f, "upperAngle", _problems);
        OrderLimit(lower, upper, "lowerAngle", "upperAngle", _problems);
        _values.enableLimit = limit.enabled;
        _values.lower = (sense < 0.0f ? -upper : lower) * kRadiansPerDegree;
        _values.upper = (sense < 0.0f ? -lower : upper) * kRadiansPerDegree;

        _values.enableMotor = motor.enabled;
        _values.motorSpeed = sense * CheckPhysicsValue(motor.speed, -PhysicsLimits::kMaxAngularSpeed, PhysicsLimits::kMaxAngularSpeed, 0.0f, "motorSpeed", _problems);
        _values.maxEffort = CheckPhysicsValue(motor.maxEffort, 0.0f, PhysicsLimits::kMaxJointEffort, 0.0f, "maxMotorTorque", _problems);

        _values.enableSpring = spring.enabled;
        _values.hertz = CheckPhysicsValue(spring.hertz, 0.0f, PhysicsLimits::kMaxSpringHertz, 0.0f, "springHertz", _problems);
        _values.dampingRatio = CheckPhysicsValue(spring.dampingRatio, 0.0f, PhysicsLimits::kMaxDamping, 0.0f, "springDampingRatio", _problems);
        constexpr float kMostTarget = PhysicsLimits::kMaxTargetDegrees;
        const float target = sense * CheckPhysicsValue(spring.target, -kMostTarget, kMostTarget, 0.0f, "targetAngle", _problems);
        // Half a turn in degrees times the factor may round past what Box2D keeps
        _values.target = eastl::clamp(target * kRadiansPerDegree, -B2_PI, B2_PI);
    }

    Optional<b2Vec2> PlaceJointAnchor(const SceneNode& bodyNode, const PhysicsFrame& aboveBody, const Vec3& anchor, float unitsPerMeter) {
        // On the node of the body itself there is always a placement
        const b2Vec2 point = PlaceCollider(bodyNode, aboveBody, bodyNode, anchor, unitsPerMeter)->Map({0.0f, 0.0f});
        if (!(std::abs(point.x) <= PhysicsLimits::kMaxMetres && std::abs(point.y) <= PhysicsLimits::kMaxMetres)) {
            return {};
        }
        return point;
    }

}  // namespace BECore
