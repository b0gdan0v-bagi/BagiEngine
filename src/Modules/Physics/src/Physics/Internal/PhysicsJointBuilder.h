#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <Physics/Internal/PhysicsPose.h>
#include <Physics/Internal/PhysicsRules.h>
#include <box2d/math_functions.h>
#include <cstdint>

namespace BECore {

    class SceneNode;

    CORE_ENUM(PhysicsJointKind, uint8_t, Revolute, Prismatic, Distance, Weld)

    /// The limit of a joint as it is written
    struct PhysicsJointLimit {
        bool enabled = false;
        float lower = 0.0f;
        float upper = 0.0f;
    };

    /// The motor of a joint as it is written; the effort is the torque or the force it has at most
    struct PhysicsJointMotor {
        bool enabled = false;
        float speed = 0.0f;
        float maxEffort = 0.0f;
    };

    /// The spring of a joint as it is written, which pulls towards the target
    struct PhysicsJointSpring {
        bool enabled = false;
        float hertz = 0.0f;
        float dampingRatio = 0.0f;
        float target = 0.0f;
    };

    /// How one of the two directions of a weld gives way as it is written; 0 hertz is rigid
    struct PhysicsJointSoftness {
        float hertz = 0.0f;
        float dampingRatio = 0.0f;
    };

    /// The numbers of a joint as a world takes them, in metres and radians
    struct PhysicsJointValues {
        PhysicsJointKind kind = PhysicsJointKind::Revolute;
        bool badAxis = false;  // there is no joint to make of the axis
        bool enableLimit = false;
        bool enableMotor = false;
        bool enableSpring = false;
        float lower = 0.0f;
        float upper = 0.0f;
        float motorSpeed = 0.0f;
        float maxEffort = 0.0f;
        float hertz = 0.0f;  // of the spring, of a weld the linear one
        float dampingRatio = 0.0f;
        float target = 0.0f;
        float angularHertz = 0.0f;  // of a weld
        float angularDampingRatio = 0.0f;
        float length = 0.0f;      // of a distance joint, 0 for the one measured as it is made
        b2Vec2 axis{0.0f, 0.0f};  // of a slider, in the space of the node of body A
        Vec3 direction;           // of a hinge or a slider: the whole axis as written, which the 3D world takes

        /// Whether a 3D world reads no spring: a constraint of a hinge or a slider has one motor there
        [[nodiscard]] bool IgnoresSpringIn3D() const {
            return (kind == PhysicsJointKind::Revolute || kind == PhysicsJointKind::Prismatic) && enableMotor && enableSpring;
        }
    };

    /**
     * @brief Makes the numbers of a joint: JointComponent::BuildJoint() gives them as they are written
     *
     * A number out of range is clamped and is an error in the problems. Lengths and linear speeds are written in scene units. @p world is the kind the
     * numbers are for: the 2D one reads of an axis only what the plane holds, the 3D one all of it, and nothing is mirrored for it.
     */
    class PhysicsJointBuilder {
    public:
        PhysicsJointBuilder(float unitsPerMeter, ComponentProblems& problems, PhysicsWorldKind world = PhysicsWorldKind::TwoD)
            : _problems(problems), _unitsPerMeter(unitsPerMeter), _in3D(world == PhysicsWorldKind::ThreeD) {}

        /// A hinge about @p axis; the angles of the limit and the target are in degrees
        void AddRevolute(const Vec3& axis, const PhysicsJointLimit& limit, const PhysicsJointMotor& motor, const PhysicsJointSpring& spring);
        /// A slider along @p axis
        void AddPrismatic(const Vec3& axis, const PhysicsJointLimit& limit, const PhysicsJointMotor& motor, const PhysicsJointSpring& spring);
        /// Two anchors @p length apart; a bound of 0 of the limit is none, and the target of the spring is not read
        void AddDistance(float length, const PhysicsJointLimit& limit, const PhysicsJointMotor& motor, const PhysicsJointSpring& spring);
        void AddWeld(const PhysicsJointSoftness& linear, const PhysicsJointSoftness& angular);

        [[nodiscard]] const PhysicsJointValues& GetValues() const {
            return _values;
        }

    private:
        /// @p value in scene units, within what a world reaches, and as the metres Box2D takes
        float CheckLength(float value, float least, StringView field);
        /// The motor of a joint that moves along a line
        void AddLinearMotor(const PhysicsJointMotor& motor);
        void AddMotor(bool enabled, float speed, float maxEffort, StringView effortField);
        void AddSpring(const PhysicsJointSpring& spring);

        ComponentProblems& _problems;
        float _unitsPerMeter;
        bool _in3D;
        PhysicsJointValues _values;
    };

    /**
     * @brief Where the anchor @p anchor of @p bodyNode is in its body, in metres: the point a collider of that node with this `offset` is centred on
     *
     * @p aboveBody is ComposeAbove(bodyNode). Empty when that is not a place Box2D takes.
     */
    [[nodiscard]] Optional<b2Vec2> PlaceJointAnchor(const SceneNode& bodyNode, const PhysicsFrame& aboveBody, const Vec3& anchor, float unitsPerMeter);

    /**
     * @brief How the frames of a joint are turned in body A, of @p bodyNode: a slider along its axis as the scales of that node leave it, any other
     * joint not at all
     *
     * Empty when the axis of @p values gives the 2D world no joint.
     */
    [[nodiscard]] Optional<b2Rot> PlaceJointAxis(const SceneNode& bodyNode, const PhysicsFrame& aboveBody, const PhysicsJointValues& values);

}  // namespace BECore
