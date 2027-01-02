#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <Physics/Internal/PhysicsPose.h>
#include <box2d/math_functions.h>
#include <cstdint>

/**
 * @file PhysicsRules.h
 * @brief What of the content a physics world takes: the ranges of the fields, which body owns which node and which bodies a joint names
 *
 * No number from a file or a client reaches Box2D unchecked, since a refused input there is an assertion. A run logs what is found here and
 * `content_validate` lists it.
 */

namespace BECore {

    class CharacterControllerComponent;
    class ColliderComponent;
    class IComponent;
    class JointComponent;
    class PhysicsWorld2DComponent;
    class PhysicsWorld3DComponent;
    class RigidBodyComponent;
    class RopeComponent;
    class Scene;
    class SceneNode;
    class ThreadPool;
    struct CharacterSettings;
    struct RigidBodySettings;

    namespace PhysicsLimits {
        /// How far from the origin a body may stand and a shape may reach from its body, in metres: Box2D's own bound of a sane position
        inline constexpr float kMaxMetres = 1.0e5f;
        /// Of each coordinate of the ends of a query, in metres: bodies stand within kMaxMetres, and a much longer cast loses the precision of Jolt's tests
        inline constexpr float kMaxQueryMetres = 100.0f * kMaxMetres;
        /// Of the product of the scales above a body
        inline constexpr float kMinScale = 1.0e-6f;
        inline constexpr float kMaxScale = 1.0e6f;
        /// The least side or radius of a 3D shape, in metres: Jolt holds far less, but the mass and the contacts of a speck are noise
        inline constexpr float kMinShapeMetres = 1.0e-3f;
        /// The rounding of a convex hull's corners, in metres; Jolt makes it smaller for a hull too small to hold it
        inline constexpr float kHullConvexRadiusMetres = 0.05f;
        /// The least ball that fits inside a convex hull, in metres: Jolt builds a hull of flat or collinear points with no volume and no mass
        inline constexpr float kMinHullInnerRadiusMetres = 0.5f * kMinShapeMetres;
        inline constexpr float kDefaultUnitsPerMeter = 100.0f;
        inline constexpr float kMinUnitsPerMeter = 1.0e-3f;
        inline constexpr float kMaxUnitsPerMeter = 1.0e6f;
        /// The 3D world is in metres by default: scene units of 3D content are metres
        inline constexpr float kDefaultUnitsPerMeter3D = 1.0f;
        inline constexpr int32_t kMinCollisionSteps = 1;
        inline constexpr int32_t kMaxCollisionSteps = 64;
        inline constexpr uint32_t kDefaultMaxBodies = 10240;
        /// Jolt reserves tables for this many bodies at the build, and its pair and contact queues are a multiple of it
        inline constexpr uint32_t kMaxBodies = 262144;
        inline constexpr int32_t kMinSubSteps = 1;
        inline constexpr int32_t kMaxSubSteps = 64;
        inline constexpr float kDefaultGravity = 9.81f;
        inline constexpr float kMaxGravity = 1.0e5f;  // of each axis, in m/s^2
        inline constexpr float kMaxGravityScale = 1.0e4f;
        inline constexpr float kMaxSpeed = 1.0e5f;         // of each axis, in m/s
        inline constexpr float kDefaultHitSpeed = 100.0f;  // in scene units per second
        inline constexpr float kDefaultHitSpeed3D = 1.0f;  // in scene units per second
        inline constexpr float kMaxAngularSpeed = 1.0e5f;  // in rad/s
        /// Of each axis of a push waiting for a step, in scene units: a sum of pushes stays finite in it and in metres
        inline constexpr float kMaxPush = 1.0e18f;
        inline constexpr float kMaxDamping = 1.0e5f;
        /// A density is 0 or at least this: the inverse of a mass near nothing is not a number
        inline constexpr float kMinDensity = 1.0e-6f;
        inline constexpr float kMaxDensity = 1.0e6f;
        inline constexpr float kMaxFriction = 1.0e4f;
        inline constexpr float kMaxRestitution = 1.0e2f;
        inline constexpr float kMaxSpringHertz = 1.0e5f;
        inline constexpr float kMaxJointEffort = 1.0e10f;  // a force in N or a torque in N m
        /// Jolt reads a slope of 0 as no limit at all, and at a right angle a wall is a floor
        inline constexpr float kMinSlopeDegrees = 1.0f;
        inline constexpr float kMaxSlopeDegrees = 89.0f;
        inline constexpr float kDefaultSlopeDegrees = 50.0f;
        inline constexpr float kDefaultStepHeight = 0.4f;  // in scene units
        inline constexpr float kDefaultCharacterMass = 70.0f;
        inline constexpr float kMaxCharacterMass = 1.0e6f;
        inline constexpr float kDefaultPushForce = 100.0f;
        inline constexpr int32_t kMinRopeSegments = 2;
        /// The equations of the lengths lose their accuracy as a chain grows
        inline constexpr int32_t kMaxRopeSegments = 128;
        /// A shorter rope is not laid: its segments would be specks
        inline constexpr float kMinRopeMetres = 1.0e-2f;
        inline constexpr float kMaxRopeMetres = 1.0e3f;
        inline constexpr float kMaxRopeRadiusMetres = 10.0f;
        inline constexpr float kMaxRopeSwitchSeconds = 60.0f;
        /// Box2D holds a hinge within 0.99 of half a turn
        inline constexpr float kMaxLimitDegrees = 178.0f;
        inline constexpr float kMaxTargetDegrees = 180.0f;
    }  // namespace PhysicsLimits

    /// The settings of a world as Box2D takes them
    struct PhysicsWorldValues {
        b2Vec2 gravity{0.0f, 0.0f};
        float unitsPerMeter = PhysicsLimits::kDefaultUnitsPerMeter;
        int32_t subSteps = PhysicsLimits::kMinSubSteps;
        float hitSpeedThreshold = 0.0f;  // in metres per second
    };

    /// The settings of a 3D world as Jolt takes them
    struct PhysicsWorld3DValues {
        Vec3 gravity{0.0f, -PhysicsLimits::kDefaultGravity, 0.0f};  // in metres per second squared
        float unitsPerMeter = PhysicsLimits::kDefaultUnitsPerMeter3D;
        int32_t collisionSteps = PhysicsLimits::kMinCollisionSteps;
        uint32_t maxBodies = PhysicsLimits::kDefaultMaxBodies;
        float hitSpeedThreshold = 0.0f;  // in metres per second
    };

    /// The numbers of a body as Box2D takes them, lengths in metres
    struct PhysicsBodyValues {
        b2Vec2 linearVelocity{0.0f, 0.0f};
        float angularVelocity = 0.0f;
        float linearDamping = 0.0f;
        float angularDamping = 0.0f;
        float gravityScale = 1.0f;
    };

    /// The numbers of a body as Jolt takes them: lengths in metres, the angular velocity in rad/s about each axis
    struct PhysicsBodyValues3D {
        Vec3 linearVelocity;
        Vec3 angularVelocity;
        float linearDamping = 0.0f;
        float angularDamping = 0.0f;
        float gravityScale = 1.0f;
    };

    /// The numbers of a character as Jolt takes them: lengths in metres, the slope in degrees
    struct PhysicsCharacterValues3D {
        Vec3 moveVelocity;
        float maxSlope = PhysicsLimits::kDefaultSlopeDegrees;
        float stepHeight = 0.0f;
        float gravityScale = 1.0f;
        float mass = PhysicsLimits::kDefaultCharacterMass;
        float maxPushForce = PhysicsLimits::kDefaultPushForce;
    };

    /// The numbers of a rope as a step takes them, lengths in metres
    struct PhysicsRopeValues3D {
        uint32_t segments = 0;
        float length = 0.0f;  // 0: the distance between the pins
        float radius = 0.0f;
        float stiffness = 0.0f;
        float damping = 0.0f;
        float friction = 0.0f;
        float switchSeconds = 0.0f;
    };

    /// The numbers of the surface and the matter of a shape as Box2D takes them
    struct PhysicsMaterial {
        float density = 0.0f;
        float friction = 0.0f;
        float restitution = 0.0f;
    };

    /// Why a RigidBodyComponent has no body in the world
    CORE_ENUM(PhysicsBodyRefusal, uint8_t, None, NoTransform, UnevenScaleAbove, MovingBodyAbove, OutOfReach)

    /**
     * @brief Why a CharacterControllerComponent has no character in the world; ColliderDisabled is a state the game chose and is logged by nothing
     */
    CORE_ENUM(PhysicsCharacterRefusal, uint8_t, None, TwoDimensional, BodyOnNode, NoTransform, MovingBodyAbove, UnevenScale, OutOfReach, NoCollider, ColliderDisabled, MeshCollider, SecondController)

    /// Which kind of world simulates a scene: the one whose world component the scene has, and 2D where it has both
    CORE_ENUM(PhysicsWorldKind, uint8_t, None, TwoD, ThreeD)

    /// Why a joint component has no joint in the world; A and B are the side of the field that says why
    CORE_ENUM(PhysicsJointRefusal, uint8_t, None, NoNodeA, NoNodeB, NoBodyA, NoBodyB, SameBody, BadAnchorA, BadAnchorB, BadAxis)

    /// The bodies the paths of a joint name
    struct PhysicsJointTargets {
        RigidBodyComponent* bodyA = nullptr;
        RigidBodyComponent* bodyB = nullptr;
        PhysicsJointRefusal refusalA = PhysicsJointRefusal::None;  // why bodyA is not to be joined
        PhysicsJointRefusal refusalB = PhysicsJointRefusal::None;
    };

    /// A push as a world takes it
    struct PhysicsPush {
        Vec3 value;
        bool cut = false;  // it was shortened
    };

    /// True for a push that is a number on every axis
    [[nodiscard]] bool IsUsablePush(const Vec3& push);

    /**
     * @brief @p push divided by @p unitsPerPush, shortened with its direction kept where its largest axis times @p changePerUnit passes @p most
     *
     * @p changePerUnit is what one unit of the push adds to a speed in one step, so no push changes a speed by more than a world takes: a velocity past
     * that is infinite in the sums of a solver, which there is an assertion.
     */
    [[nodiscard]] PhysicsPush CheckPush(const Vec3& push, double unitsPerPush, double changePerUnit, double most);

    /// The error of a step that cut a push short
    void ReportPushCut(ComponentProblems& problems);

    // Each check gives the value the world takes and adds to @p problems an error of the field where that is not the value that was written

    /// @p value between @p least and @p most, @p fallback for one that is not a number
    [[nodiscard]] float CheckPhysicsValue(float value, float least, float most, float fallback, StringView field, ComponentProblems& problems);

    /// The scale CheckWorldValues() takes for @p written, with no message and no allocation, so it may be asked every frame
    [[nodiscard]] float TakenUnitsPerMeter(float written, float fallback);

    [[nodiscard]] PhysicsWorldValues CheckWorldValues(const PhysicsWorld2DComponent& component, ComponentProblems& problems);
    [[nodiscard]] PhysicsWorld3DValues CheckWorld3DValues(const PhysicsWorld3DComponent& component, ComponentProblems& problems);
    [[nodiscard]] PhysicsBodyValues CheckBodyValues(const RigidBodySettings& settings, float unitsPerMeter, ComponentProblems& problems);
    [[nodiscard]] PhysicsBodyValues3D CheckBodyValues3D(const RigidBodySettings& settings, float unitsPerMeter, ComponentProblems& problems);
    /// @p velocity in scene units per second, the answer in metres per second
    [[nodiscard]] b2Vec2 CheckLinearVelocity(const Vec3& velocity, float unitsPerMeter, ComponentProblems& problems);
    [[nodiscard]] float CheckAngularVelocity(const Vec3& velocity, ComponentProblems& problems);
    /// The 3D twins: @p velocity in scene units per second, the answer in metres per second, all three components
    [[nodiscard]] Vec3 CheckLinearVelocity3D(const Vec3& velocity, float unitsPerMeter, ComponentProblems& problems);
    [[nodiscard]] Vec3 CheckAngularVelocity3D(const Vec3& velocity, ComponentProblems& problems);
    [[nodiscard]] float CheckLinearDamping(float damping, ComponentProblems& problems);
    [[nodiscard]] float CheckAngularDamping(float damping, ComponentProblems& problems);
    [[nodiscard]] float CheckGravityScale(float scale, ComponentProblems& problems);
    /// @p settings in scene units, the answer as Jolt takes them
    [[nodiscard]] PhysicsCharacterValues3D CheckCharacterValues3D(const CharacterSettings& settings, float unitsPerMeter, ComponentProblems& problems);
    /// @p component in scene units
    [[nodiscard]] PhysicsRopeValues3D CheckRopeValues3D(const RopeComponent& component, float unitsPerMeter, ComponentProblems& problems);
    [[nodiscard]] PhysicsMaterial CheckMaterial(const ColliderComponent& component, ComponentProblems& problems);
    /// True for an offset that is a place
    [[nodiscard]] bool IsUsableOffset(const Vec3& offset);
    /// False, with the error, for an offset that is not a place
    [[nodiscard]] bool CheckOffset(const Vec3& offset, ComponentProblems& problems);
    /// For a person, why @p field gives no shape: it would reach farther than kMaxMetres
    [[nodiscard]] String DescribeShapeOutOfReach(StringView field);

    /// The threads a new world asks for: @p requested, else the setting `physicsThreads`, else those of @p pool and the one that steps; each kind of world
    /// then clamps it to what its engine takes
    [[nodiscard]] uint32_t RequestedPhysicsThreads(uint32_t requested, const ThreadPool* pool);

    /// A number for each component of @p node and below it, in tree order: a node's own, then its children's. The order a world creates its objects in
    void NumberPhysicsComponents(const SceneNode& node, HashMap<const IComponent*, uint32_t>& order);

    /// The first RigidBodyComponent of @p node, null without one
    [[nodiscard]] RigidBodyComponent* FindBodyComponent(const SceneNode& node);

    /// The nearest of @p node and the nodes above it that holds a RigidBodyComponent, whose body the colliders of @p node belong to; null without one
    [[nodiscard]] const SceneNode* FindBodyNode(const SceneNode& node);

    /// The first CharacterControllerComponent of @p node, null without one
    [[nodiscard]] CharacterControllerComponent* FindCharacterComponent(const SceneNode& node);

    /**
     * @brief The nearest of @p node and the nodes above it that holds a CharacterControllerComponent with no RigidBodyComponent on the way up to it,
     * its own node's included: the colliders of @p node then belong to the character and to no body. Null without one
     */
    [[nodiscard]] const SceneNode* FindCharacterNode(const SceneNode& node);

    /// The collider a character of @p node takes its shape from: the first of the node that is enabled and no sensor; null without one
    [[nodiscard]] ColliderComponent* FindCharacterCollider(const SceneNode& node);

    /// True when @p node has a collider that is no sensor, enabled or not
    [[nodiscard]] bool HasSolidCollider(const SceneNode& node);

    /// The nearest node above @p node with a body that is not static; null without one
    [[nodiscard]] const SceneNode* FindMovingBodyNodeAbove(const SceneNode& node);

    /// The kind of world that simulates @p scene; None for a scene without a world component and for no scene (a node file)
    [[nodiscard]] PhysicsWorldKind FindWorldKind(const Scene* scene);

    /// The units per metre of the world that simulates @p scene, the default one of the 2D world for a scene without a world and for no scene
    [[nodiscard]] float FindUnitsPerMeter(const Scene* scene);
    /// Those of the scene of @p node
    [[nodiscard]] float FindUnitsPerMeter(const SceneNode& node);

    /// Where a body of @p inputs stands, in metres; empty when that is farther than Box2D takes, or is not a number
    [[nodiscard]] Optional<b2Transform> ToBodyPose(const PhysicsBodyInputs& inputs, float unitsPerMeter);

    /// Where a world would stand a body
    struct PhysicsBodyPlace {
        PhysicsFrame above;  // ComposeAbove() of its node
        b2Transform pose;    // in metres
    };

    /**
     * @brief Where a world would stand a body of @p node, @p dynamic or not, read from the components alone; empty where it would make none
     * (SyncPhysicsBodies). Neither the body component nor its being enabled is asked for
     */
    [[nodiscard]] Optional<PhysicsBodyPlace> PlaceBodyWithoutWorld(const SceneNode& node, bool dynamic, float unitsPerMeter);

    /// For a person, why @p node has no body; @p refusal is not None
    [[nodiscard]] String DescribeBodyRefusal(PhysicsBodyRefusal refusal, const SceneNode& node);

    /**
     * @brief What the paths of @p joint name below @p root, the root of its scene
     *
     * @p segmentBuffer is scratch: a caller that keeps it allocates nothing once it holds the longest name.
     */
    [[nodiscard]] PhysicsJointTargets FindPhysicsJointTargets(SceneNode& root, const JointComponent& joint, String& segmentBuffer);

    /// The error that says why @p joint has no joint; @p refusal is not None
    void ReportPhysicsJointRefusal(PhysicsJointRefusal refusal, const JointComponent& joint, ComponentProblems& problems);

    /// The warning of a collider on a character node, or below it, that is not the shape of the character
    void ReportLeftOutOfCharacter(ComponentProblems& problems);

    /// The warning of a hinge or a slider of a 3D world that has both its motor and its spring enabled
    void ReportIgnoredJointSpring3D(ComponentProblems& problems);

    /// The path of @p node, for a message
    [[nodiscard]] String PhysicsNodePath(const SceneNode& node);

    /// One line in the log for each of @p problems, of its severity, naming @p component and its node
    void LogPhysicsProblems(const IComponent& component, const ComponentProblems& problems);

}  // namespace BECore
