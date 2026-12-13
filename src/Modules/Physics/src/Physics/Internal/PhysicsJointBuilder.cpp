#include "PhysicsJointBuilder.h"

#include <Physics/Internal/ColliderShapeBuilder.h>
#include <Physics/Internal/PhysicsRules.h>
#include <box2d/constants.h>
#include <cmath>

namespace BECore {

    namespace {

        constexpr float kRadiansPerDegree = B2_PI / 180.0f;

        /// True for a vector that points somewhere
        bool IsDirection(const Vec3& axis) {
            return std::isfinite(axis.x) && std::isfinite(axis.y) && std::isfinite(axis.z) && (axis.x != 0.0f || axis.y != 0.0f || axis.z != 0.0f);
        }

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
        _values.badAxis = _in3D ? !IsDirection(axis) : !(axis.z > 0.0f || axis.z < 0.0f);
        _values.direction = axis;
        // The plane has no axis to turn about but Z, so one against it is a hinge seen from behind
        const float sense = !_in3D && axis.z < 0.0f ? -1.0f : 1.0f;

        constexpr float kMostLimit = PhysicsLimits::kMaxLimitDegrees;
        float lower = CheckPhysicsValue(limit.lower, -kMostLimit, kMostLimit, 0.0f, "lowerAngle", _problems);
        float upper = CheckPhysicsValue(limit.upper, -kMostLimit, kMostLimit, 0.0f, "upperAngle", _problems);
        OrderLimit(lower, upper, "lowerAngle", "upperAngle", _problems);
        _values.enableLimit = limit.enabled;
        _values.lower = (sense < 0.0f ? -upper : lower) * kRadiansPerDegree;
        _values.upper = (sense < 0.0f ? -lower : upper) * kRadiansPerDegree;

        const float speed = CheckPhysicsValue(motor.speed, -PhysicsLimits::kMaxAngularSpeed, PhysicsLimits::kMaxAngularSpeed, 0.0f, "motorSpeed", _problems);
        AddMotor(motor.enabled, sense * speed, motor.maxEffort, "maxMotorTorque");

        AddSpring(spring);
        constexpr float kMostTarget = PhysicsLimits::kMaxTargetDegrees;
        const float target = sense * CheckPhysicsValue(spring.target, -kMostTarget, kMostTarget, 0.0f, "targetAngle", _problems);
        // Half a turn in degrees times the factor may round past what Box2D keeps
        _values.target = eastl::clamp(target * kRadiansPerDegree, -B2_PI, B2_PI);
    }

    void PhysicsJointBuilder::AddPrismatic(const Vec3& axis, const PhysicsJointLimit& limit, const PhysicsJointMotor& motor, const PhysicsJointSpring& spring) {
        _values = {};
        _values.kind = PhysicsJointKind::Prismatic;
        _values.badAxis = _in3D ? !IsDirection(axis) : !(std::isfinite(axis.x) && std::isfinite(axis.y) && (axis.x != 0.0f || axis.y != 0.0f));
        _values.axis = {axis.x, axis.y};
        _values.direction = axis;

        constexpr float kEitherWay = -PhysicsLimits::kMaxMetres;
        float lower = CheckLength(limit.lower, kEitherWay, "lowerTranslation");
        float upper = CheckLength(limit.upper, kEitherWay, "upperTranslation");
        OrderLimit(lower, upper, "lowerTranslation", "upperTranslation", _problems);
        _values.enableLimit = limit.enabled;
        _values.lower = lower;
        _values.upper = upper;

        AddLinearMotor(motor);
        AddSpring(spring);
        _values.target = CheckLength(spring.target, kEitherWay, "targetTranslation");
    }

    void PhysicsJointBuilder::AddDistance(float length, const PhysicsJointLimit& limit, const PhysicsJointMotor& motor, const PhysicsJointSpring& spring) {
        _values = {};
        _values.kind = PhysicsJointKind::Distance;

        // Box2D holds no two anchors closer than its slop
        const float rest = CheckLength(length, 0.0f, "length");
        _values.length = rest > 0.0f ? eastl::max(rest, B2_LINEAR_SLOP) : 0.0f;

        float lower = CheckLength(limit.lower, 0.0f, "minLength");
        float upper = CheckLength(limit.upper, 0.0f, "maxLength");
        if (upper > 0.0f) {
            OrderLimit(lower, upper, "minLength", "maxLength", _problems);
        }
        _values.enableLimit = limit.enabled;
        _values.lower = eastl::max(lower, B2_LINEAR_SLOP);
        _values.upper = upper > 0.0f ? eastl::max(upper, B2_LINEAR_SLOP) : PhysicsLimits::kMaxMetres;

        AddLinearMotor(motor);
        AddSpring(spring);
    }

    void PhysicsJointBuilder::AddWeld(const PhysicsJointSoftness& linear, const PhysicsJointSoftness& angular) {
        _values = {};
        _values.kind = PhysicsJointKind::Weld;
        _values.hertz = CheckPhysicsValue(linear.hertz, 0.0f, PhysicsLimits::kMaxSpringHertz, 0.0f, "linearHertz", _problems);
        _values.dampingRatio = CheckPhysicsValue(linear.dampingRatio, 0.0f, PhysicsLimits::kMaxDamping, 0.0f, "linearDampingRatio", _problems);
        _values.angularHertz = CheckPhysicsValue(angular.hertz, 0.0f, PhysicsLimits::kMaxSpringHertz, 0.0f, "angularHertz", _problems);
        _values.angularDampingRatio = CheckPhysicsValue(angular.dampingRatio, 0.0f, PhysicsLimits::kMaxDamping, 0.0f, "angularDampingRatio", _problems);
    }

    float PhysicsJointBuilder::CheckLength(float value, float least, StringView field) {
        const float taken = CheckPhysicsValue(value, least * _unitsPerMeter, PhysicsLimits::kMaxMetres * _unitsPerMeter, 0.0f, field, _problems);
        // The way there and back may round past the bound
        return eastl::clamp(taken / _unitsPerMeter, least, PhysicsLimits::kMaxMetres);
    }

    void PhysicsJointBuilder::AddLinearMotor(const PhysicsJointMotor& motor) {
        const float most = PhysicsLimits::kMaxSpeed * _unitsPerMeter;
        const float speed = CheckPhysicsValue(motor.speed, -most, most, 0.0f, "motorSpeed", _problems);
        AddMotor(motor.enabled, speed / _unitsPerMeter, motor.maxEffort, "maxMotorForce");
    }

    void PhysicsJointBuilder::AddMotor(bool enabled, float speed, float maxEffort, StringView effortField) {
        _values.enableMotor = enabled;
        _values.motorSpeed = speed;
        _values.maxEffort = CheckPhysicsValue(maxEffort, 0.0f, PhysicsLimits::kMaxJointEffort, 0.0f, effortField, _problems);
    }

    void PhysicsJointBuilder::AddSpring(const PhysicsJointSpring& spring) {
        _values.enableSpring = spring.enabled;
        _values.hertz = CheckPhysicsValue(spring.hertz, 0.0f, PhysicsLimits::kMaxSpringHertz, 0.0f, "springHertz", _problems);
        _values.dampingRatio = CheckPhysicsValue(spring.dampingRatio, 0.0f, PhysicsLimits::kMaxDamping, 0.0f, "springDampingRatio", _problems);
    }

    Optional<b2Vec2> PlaceJointAnchor(const SceneNode& bodyNode, const PhysicsFrame& aboveBody, const Vec3& anchor, float unitsPerMeter) {
        // On the node of the body itself there is always a placement
        const b2Vec2 point = PlaceCollider(bodyNode, aboveBody, bodyNode, anchor, unitsPerMeter)->Map({0.0f, 0.0f});
        if (!(std::abs(point.x) <= PhysicsLimits::kMaxMetres && std::abs(point.y) <= PhysicsLimits::kMaxMetres)) {
            return {};
        }
        return point;
    }

    Optional<b2Rot> PlaceJointAxis(const SceneNode& bodyNode, const PhysicsFrame& aboveBody, const PhysicsJointValues& values) {
        if (values.badAxis) {
            return {};
        }
        if (values.kind != PhysicsJointKind::Prismatic) {
            return b2Rot_identity;
        }
        const ColliderPlacement placement = *PlaceCollider(bodyNode, aboveBody, bodyNode, {}, 1.0f);
        const b2Vec2 direction = b2Add(b2MulSV(values.axis.x, placement.MapAxisX()), b2MulSV(values.axis.y, placement.MapAxisY()));
        const float size = eastl::max(std::abs(direction.x), std::abs(direction.y));
        if (!(std::isfinite(direction.x) && std::isfinite(direction.y) && size > 0.0f)) {
            return {};
        }
        // Divided by its own size first, since the square of a very long or short axis is no float
        const b2Vec2 unit = b2Normalize({direction.x / size, direction.y / size});
        return b2Rot{unit.x, unit.y};
    }

}  // namespace BECore
