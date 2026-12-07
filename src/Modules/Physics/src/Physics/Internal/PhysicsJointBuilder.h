#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <Physics/Internal/PhysicsPose.h>
#include <box2d/math_functions.h>
#include <cstdint>

namespace BECore {

    class SceneNode;

    CORE_ENUM(PhysicsJointKind, uint8_t, Revolute)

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

    /// The numbers of a joint as Box2D takes them, in metres and radians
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
        float hertz = 0.0f;
        float dampingRatio = 0.0f;
        float target = 0.0f;
    };

    /**
     * @brief Makes the numbers of a joint: JointComponent::BuildJoint() gives them as they are written
     *
     * A number out of range is clamped and is an error in the problems.
     */
    class PhysicsJointBuilder {
    public:
        explicit PhysicsJointBuilder(ComponentProblems& problems) : _problems(problems) {}

        /// A hinge about @p axis; the angles of the limit and the target are in degrees
        void AddRevolute(const Vec3& axis, const PhysicsJointLimit& limit, const PhysicsJointMotor& motor, const PhysicsJointSpring& spring);

        [[nodiscard]] const PhysicsJointValues& GetValues() const {
            return _values;
        }

    private:
        ComponentProblems& _problems;
        PhysicsJointValues _values;
    };

    /**
     * @brief Where the anchor @p anchor of @p bodyNode is in its body, in metres: the point a collider of that node with this `offset` is centred on
     *
     * @p aboveBody is ComposeAbove(bodyNode). Empty when that is not a place Box2D takes.
     */
    [[nodiscard]] Optional<b2Vec2> PlaceJointAnchor(const SceneNode& bodyNode, const PhysicsFrame& aboveBody, const Vec3& anchor, float unitsPerMeter);

}  // namespace BECore
