#include "PhysicsRules.h"

#include <BECore/Application/ApplicationConfig.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodePath.h>
#include <Physics/Components/CharacterControllerComponent.h>
#include <Physics/Components/ColliderComponent.h>
#include <Physics/Components/JointComponent.h>
#include <Physics/Components/PhysicsWorld2DComponent.h>
#include <Physics/Components/PhysicsWorld3DComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Components/RopeComponent.h>
#include <Physics/Internal/PhysicsPose.h>
#include <Physics/Internal/PhysicsWorld2DState.h>
#include <Physics/Jolt/PhysicsWorld3DState.h>
#include <Physics/PhysicsWorld2D.h>
#include <Physics/PhysicsWorld3D.h>
#include <TaskSystem/ThreadPool.h>
#include <cmath>

namespace BECore {

    namespace {

        /// @p value between @p least and @p most, @p fallback for one that is not a number
        float TakenPhysicsValue(float value, float least, float most, float fallback) {
            return !std::isfinite(value) ? fallback : eastl::clamp(value, least, most);
        }

        /// Each axis of @p velocity, the field @p field, within @p most either way
        Vec3 CheckVelocity3D(const Vec3& velocity, float most, StringView field, ComponentProblems& problems) {
            const float x = CheckPhysicsValue(velocity.x, -most, most, 0.0f, field, problems);
            const float y = CheckPhysicsValue(velocity.y, -most, most, 0.0f, field, problems);
            const float z = CheckPhysicsValue(velocity.z, -most, most, 0.0f, field, problems);
            return {x, y, z};
        }

        float CheckDensity(float density, ComponentProblems& problems) {
            const float least = density > 0.0f ? PhysicsLimits::kMinDensity : 0.0f;
            return CheckPhysicsValue(density, least, PhysicsLimits::kMaxDensity, 1.0f, "density", problems);
        }

        /// Not above 0 is no scale at all, where one past a bound is that bound
        float CheckUnitsPerMeter(float units, float fallback, ComponentProblems& problems) {
            if (units > 0.0f) {
                return CheckPhysicsValue(units, PhysicsLimits::kMinUnitsPerMeter, PhysicsLimits::kMaxUnitsPerMeter, fallback, "unitsPerMeter", problems);
            }
            problems.Add(ContentSeverity::Error, "unitsPerMeter", Format("'unitsPerMeter' is {}, not above 0: it is taken as {}", units, fallback));
            return fallback;
        }

        PhysicsJointRefusal FindJointTarget(SceneNode& root, StringView path, String& segmentBuffer, PhysicsJointRefusal noNode, PhysicsJointRefusal noBody, RigidBodyComponent*& body) {
            // An empty path would be the child of the root with no name
            if (path.empty()) {
                return noNode;
            }
            const auto node = FindSceneNodeByPath(root, path, segmentBuffer);
            if (!node || *node == nullptr) {
                return noNode;
            }
            body = FindBodyComponent(**node);
            return body != nullptr ? PhysicsJointRefusal::None : noBody;
        }

    }  // namespace

    float CheckPhysicsValue(float value, float least, float most, float fallback, StringView field, ComponentProblems& problems) {
        const float taken = TakenPhysicsValue(value, least, most, fallback);
        if (!(taken == value)) {
            problems.Add(ContentSeverity::Error, field, Format("'{}' is {}, outside what the physics world takes ({} to {}): it is taken as {}", field, value, least, most, taken));
        }
        return taken;
    }

    float TakenUnitsPerMeter(float written, float fallback) {
        return written > 0.0f ? TakenPhysicsValue(written, PhysicsLimits::kMinUnitsPerMeter, PhysicsLimits::kMaxUnitsPerMeter, fallback) : fallback;
    }

    PhysicsWorldValues CheckWorldValues(const PhysicsWorld2DComponent& component, ComponentProblems& problems) {
        PhysicsWorldValues values;
        const Vec3 gravity = component.GetGravity();
        values.gravity.x = CheckPhysicsValue(gravity.x, -PhysicsLimits::kMaxGravity, PhysicsLimits::kMaxGravity, 0.0f, "gravity", problems);
        values.gravity.y = CheckPhysicsValue(gravity.y, -PhysicsLimits::kMaxGravity, PhysicsLimits::kMaxGravity, PhysicsLimits::kDefaultGravity, "gravity", problems);
        values.unitsPerMeter = CheckUnitsPerMeter(component.GetUnitsPerMeter(), values.unitsPerMeter, problems);
        const int32_t subSteps = component.GetSubSteps();
        values.subSteps = eastl::clamp(subSteps, PhysicsLimits::kMinSubSteps, PhysicsLimits::kMaxSubSteps);
        if (values.subSteps != subSteps) {
            problems.Add(ContentSeverity::Error, "subSteps",
                         Format("'subSteps' is {}, outside {} to {}: it is taken as {}", subSteps, PhysicsLimits::kMinSubSteps, PhysicsLimits::kMaxSubSteps, values.subSteps));
        }
        const float mostSpeed = PhysicsLimits::kMaxSpeed * values.unitsPerMeter;
        const float hitSpeed = CheckPhysicsValue(component.GetHitSpeedThreshold(), 0.0f, mostSpeed, PhysicsLimits::kDefaultHitSpeed, "hitSpeedThreshold", problems);
        values.hitSpeedThreshold = hitSpeed / values.unitsPerMeter;
        return values;
    }

    PhysicsWorld3DValues CheckWorld3DValues(const PhysicsWorld3DComponent& component, ComponentProblems& problems) {
        PhysicsWorld3DValues values;
        const Vec3 gravity = component.GetGravity();
        values.gravity.x = CheckPhysicsValue(gravity.x, -PhysicsLimits::kMaxGravity, PhysicsLimits::kMaxGravity, 0.0f, "gravity", problems);
        values.gravity.y = CheckPhysicsValue(gravity.y, -PhysicsLimits::kMaxGravity, PhysicsLimits::kMaxGravity, -PhysicsLimits::kDefaultGravity, "gravity", problems);
        values.gravity.z = CheckPhysicsValue(gravity.z, -PhysicsLimits::kMaxGravity, PhysicsLimits::kMaxGravity, 0.0f, "gravity", problems);
        values.unitsPerMeter = CheckUnitsPerMeter(component.GetUnitsPerMeter(), values.unitsPerMeter, problems);
        const int32_t steps = component.GetCollisionSteps();
        values.collisionSteps = eastl::clamp(steps, PhysicsLimits::kMinCollisionSteps, PhysicsLimits::kMaxCollisionSteps);
        if (values.collisionSteps != steps) {
            problems.Add(ContentSeverity::Error, "collisionSteps",
                         Format("'collisionSteps' is {}, outside {} to {}: it is taken as {}", steps, PhysicsLimits::kMinCollisionSteps, PhysicsLimits::kMaxCollisionSteps, values.collisionSteps));
        }
        const uint32_t bodies = component.GetMaxBodies();
        values.maxBodies = eastl::clamp(bodies, uint32_t{1}, PhysicsLimits::kMaxBodies);
        if (values.maxBodies != bodies) {
            problems.Add(ContentSeverity::Error, "maxBodies", Format("'maxBodies' is {}, outside {} to {}: it is taken as {}", bodies, 1, PhysicsLimits::kMaxBodies, values.maxBodies));
        }
        const float mostSpeed = PhysicsLimits::kMaxSpeed * values.unitsPerMeter;
        const float hitSpeed = CheckPhysicsValue(component.GetHitSpeedThreshold(), 0.0f, mostSpeed, PhysicsLimits::kDefaultHitSpeed3D, "hitSpeedThreshold", problems);
        values.hitSpeedThreshold = hitSpeed / values.unitsPerMeter;
        return values;
    }

    uint32_t RequestedPhysicsThreads(uint32_t requested, const ThreadPool* pool) {
        if (requested == 0) {
            requested = LoadApplicationConfig().config._physicsThreads;
        }
        if (requested == 0) {
            requested = pool != nullptr ? static_cast<uint32_t>(pool->GetThreadCount()) + 1 : 1;
        }
        return requested;
    }

    bool IsUsablePush(const Vec3& push) {
        return push.IsFinite();
    }

    PhysicsPush CheckPush(const Vec3& push, double unitsPerPush, double changePerUnit, double most) {
        const double x = push.x / unitsPerPush;
        const double y = push.y / unitsPerPush;
        const double z = push.z / unitsPerPush;
        const double change = eastl::max({std::abs(x), std::abs(y), std::abs(z)}) * changePerUnit;
        const bool cut = change > most;
        const double share = cut ? most / change : 1.0;
        return {{static_cast<float>(x * share), static_cast<float>(y * share), static_cast<float>(z * share)}, cut};
    }

    void ReportPushCut(ComponentProblems& problems) {
        problems.Add(ContentSeverity::Error, {}, "a push would change the speed by more than the physics world takes in one step: it is cut short");
    }

    b2Vec2 CheckLinearVelocity(const Vec3& velocity, float unitsPerMeter, ComponentProblems& problems) {
        const float most = PhysicsLimits::kMaxSpeed * unitsPerMeter;
        const float x = CheckPhysicsValue(velocity.x, -most, most, 0.0f, "linearVelocity", problems);
        const float y = CheckPhysicsValue(velocity.y, -most, most, 0.0f, "linearVelocity", problems);
        return {x / unitsPerMeter, y / unitsPerMeter};
    }

    float CheckAngularVelocity(const Vec3& velocity, ComponentProblems& problems) {
        return CheckPhysicsValue(velocity.z, -PhysicsLimits::kMaxAngularSpeed, PhysicsLimits::kMaxAngularSpeed, 0.0f, "angularVelocity", problems);
    }

    Vec3 CheckLinearVelocity3D(const Vec3& velocity, float unitsPerMeter, ComponentProblems& problems) {
        return CheckVelocity3D(velocity, PhysicsLimits::kMaxSpeed * unitsPerMeter, "linearVelocity", problems) / unitsPerMeter;
    }

    Vec3 CheckAngularVelocity3D(const Vec3& velocity, ComponentProblems& problems) {
        const float most = PhysicsLimits::kMaxAngularSpeed;
        return {CheckPhysicsValue(velocity.x, -most, most, 0.0f, "angularVelocity", problems), CheckPhysicsValue(velocity.y, -most, most, 0.0f, "angularVelocity", problems),
                CheckPhysicsValue(velocity.z, -most, most, 0.0f, "angularVelocity", problems)};
    }

    float CheckLinearDamping(float damping, ComponentProblems& problems) {
        return CheckPhysicsValue(damping, 0.0f, PhysicsLimits::kMaxDamping, 0.0f, "linearDamping", problems);
    }

    float CheckAngularDamping(float damping, ComponentProblems& problems) {
        return CheckPhysicsValue(damping, 0.0f, PhysicsLimits::kMaxDamping, 0.0f, "angularDamping", problems);
    }

    float CheckGravityScale(float scale, ComponentProblems& problems) {
        return CheckPhysicsValue(scale, -PhysicsLimits::kMaxGravityScale, PhysicsLimits::kMaxGravityScale, 1.0f, "gravityScale", problems);
    }

    PhysicsBodyValues CheckBodyValues(const RigidBodySettings& settings, float unitsPerMeter, ComponentProblems& problems) {
        PhysicsBodyValues values;
        values.linearVelocity = CheckLinearVelocity(settings.linearVelocity, unitsPerMeter, problems);
        values.angularVelocity = CheckAngularVelocity(settings.angularVelocity, problems);
        values.linearDamping = CheckLinearDamping(settings.linearDamping, problems);
        values.angularDamping = CheckAngularDamping(settings.angularDamping, problems);
        values.gravityScale = CheckGravityScale(settings.gravityScale, problems);
        return values;
    }

    PhysicsBodyValues3D CheckBodyValues3D(const RigidBodySettings& settings, float unitsPerMeter, ComponentProblems& problems) {
        PhysicsBodyValues3D values;
        values.linearVelocity = CheckLinearVelocity3D(settings.linearVelocity, unitsPerMeter, problems);
        values.angularVelocity = CheckAngularVelocity3D(settings.angularVelocity, problems);
        values.linearDamping = CheckLinearDamping(settings.linearDamping, problems);
        values.angularDamping = CheckAngularDamping(settings.angularDamping, problems);
        values.gravityScale = CheckGravityScale(settings.gravityScale, problems);
        return values;
    }

    PhysicsCharacterValues3D CheckCharacterValues3D(const CharacterSettings& settings, float unitsPerMeter, ComponentProblems& problems) {
        PhysicsCharacterValues3D values;
        values.moveVelocity = CheckVelocity3D(settings.moveVelocity, PhysicsLimits::kMaxSpeed * unitsPerMeter, "moveVelocity", problems) / unitsPerMeter;
        values.maxSlope = CheckPhysicsValue(settings.maxSlope, PhysicsLimits::kMinSlopeDegrees, PhysicsLimits::kMaxSlopeDegrees, PhysicsLimits::kDefaultSlopeDegrees, "maxSlope", problems);
        values.stepHeight = CheckPhysicsValue(settings.stepHeight, 0.0f, PhysicsLimits::kMaxMetres * unitsPerMeter, PhysicsLimits::kDefaultStepHeight, "stepHeight", problems) / unitsPerMeter;
        values.gravityScale = CheckGravityScale(settings.gravityScale, problems);
        values.mass = CheckPhysicsValue(settings.mass, 0.0f, PhysicsLimits::kMaxCharacterMass, PhysicsLimits::kDefaultCharacterMass, "mass", problems);
        values.maxPushForce = CheckPhysicsValue(settings.maxPushForce, 0.0f, PhysicsLimits::kMaxJointEffort, PhysicsLimits::kDefaultPushForce, "maxPushForce", problems);
        return values;
    }

    PhysicsRopeValues3D CheckRopeValues3D(const RopeComponent& component, float unitsPerMeter, ComponentProblems& problems) {
        PhysicsRopeValues3D values;
        const int32_t segments = component.GetSegments();
        values.segments = static_cast<uint32_t>(eastl::clamp(segments, PhysicsLimits::kMinRopeSegments, PhysicsLimits::kMaxRopeSegments));
        if (static_cast<int32_t>(values.segments) != segments) {
            problems.Add(
                ContentSeverity::Error, "segments",
                Format("'segments' is {}, outside what a rope takes ({} to {}): it is taken as {}", segments, PhysicsLimits::kMinRopeSegments, PhysicsLimits::kMaxRopeSegments, values.segments));
        }
        values.length = CheckPhysicsValue(component.GetLength(), 0.0f, PhysicsLimits::kMaxRopeMetres * unitsPerMeter, 0.0f, "length", problems) / unitsPerMeter;
        values.radius = CheckPhysicsValue(component.GetRadius(), 0.0f, PhysicsLimits::kMaxRopeRadiusMetres * unitsPerMeter, 0.0f, "radius", problems) / unitsPerMeter;
        values.stiffness = CheckPhysicsValue(component.GetStiffness(), 0.0f, 1.0f, 0.0f, "stiffness", problems);
        values.damping = CheckPhysicsValue(component.GetDamping(), 0.0f, PhysicsLimits::kMaxDamping, 0.0f, "damping", problems);
        values.friction = CheckPhysicsValue(component.GetFriction(), 0.0f, PhysicsLimits::kMaxFriction, 0.0f, "friction", problems);
        values.switchSeconds = CheckPhysicsValue(component.GetSwitchSeconds(), 0.0f, PhysicsLimits::kMaxRopeSwitchSeconds, 0.0f, "switchSeconds", problems);
        return values;
    }

    PhysicsMaterial CheckMaterial(const ColliderComponent& component, ComponentProblems& problems) {
        PhysicsMaterial material;
        material.density = CheckDensity(component.GetDensity(), problems);
        material.friction = CheckPhysicsValue(component.GetFriction(), 0.0f, PhysicsLimits::kMaxFriction, 0.0f, "friction", problems);
        material.restitution = CheckPhysicsValue(component.GetRestitution(), 0.0f, PhysicsLimits::kMaxRestitution, 0.0f, "restitution", problems);
        return material;
    }

    bool IsUsableOffset(const Vec3& offset) {
        return std::isfinite(offset.x) && std::isfinite(offset.y);
    }

    bool CheckOffset(const Vec3& offset, ComponentProblems& problems) {
        if (IsUsableOffset(offset)) {
            return true;
        }
        problems.Add(ContentSeverity::Error, "offset", "'offset' is not a number: no shape is made");
        return false;
    }

    String DescribeShapeOutOfReach(StringView field) {
        return Format("with this '{}', the offset and the scales the shape reaches farther than {} m from its body, or is not a number: no shape is made", field, PhysicsLimits::kMaxMetres);
    }

    void NumberPhysicsComponents(const SceneNode& node, HashMap<const IComponent*, uint32_t>& order) {
        for (const auto& component : node.GetComponents()) {
            order.emplace(component.Get(), static_cast<uint32_t>(order.size()));
        }
        for (const auto& child : node.GetChildren()) {
            NumberPhysicsComponents(*child, order);
        }
    }

    RigidBodyComponent* FindBodyComponent(const SceneNode& node) {
        for (const auto& component : node.GetComponents()) {
            if (RigidBodyComponent* const body = component->Cast<RigidBodyComponent>()) {
                return body;
            }
        }
        return nullptr;
    }

    const SceneNode* FindBodyNode(const SceneNode& node) {
        for (const SceneNode* current = &node; current != nullptr; current = current->GetParent()) {
            if (FindBodyComponent(*current) != nullptr) {
                return current;
            }
        }
        return nullptr;
    }

    CharacterControllerComponent* FindCharacterComponent(const SceneNode& node) {
        for (const auto& component : node.GetComponents()) {
            if (CharacterControllerComponent* const character = component->Cast<CharacterControllerComponent>()) {
                return character;
            }
        }
        return nullptr;
    }

    const SceneNode* FindCharacterNode(const SceneNode& node) {
        for (const SceneNode* current = &node; current != nullptr; current = current->GetParent()) {
            if (FindBodyComponent(*current) != nullptr) {
                return nullptr;
            }
            if (FindCharacterComponent(*current) != nullptr) {
                return current;
            }
        }
        return nullptr;
    }

    ColliderComponent* FindCharacterCollider(const SceneNode& node) {
        for (const auto& component : node.GetComponents()) {
            // Cast<T>() of the reflection takes the exact class alone, and every collider is of a class of its own
            ColliderComponent* const collider = dynamic_cast<ColliderComponent*>(component.Get());
            if (collider != nullptr && collider->IsEnabled() && !collider->IsSensor()) {
                return collider;
            }
        }
        return nullptr;
    }

    bool HasSolidCollider(const SceneNode& node) {
        return eastl::any_of(node.GetComponents().begin(), node.GetComponents().end(), [](const IntrusivePtr<IComponent>& component) {
            const ColliderComponent* const collider = dynamic_cast<const ColliderComponent*>(component.Get());
            return collider != nullptr && !collider->IsSensor();
        });
    }

    const SceneNode* FindMovingBodyNodeAbove(const SceneNode& node) {
        for (const SceneNode* above = node.GetParent(); above != nullptr; above = above->GetParent()) {
            const RigidBodyComponent* const body = FindBodyComponent(*above);
            if (body != nullptr && body->GetBodyType() != RigidBodyType::Static) {
                return above;
            }
        }
        return nullptr;
    }

    PhysicsWorldKind FindWorldKind(const Scene* scene) {
        if (scene == nullptr) {
            return PhysicsWorldKind::None;
        }
        const PhysicsWorld2D* const world2D = scene->FindSystem<PhysicsWorld2D>();
        if (world2D != nullptr && !world2D->GetState().worlds.IsEmpty()) {
            return PhysicsWorldKind::TwoD;
        }
        const PhysicsWorld3D* const world3D = scene->FindSystem<PhysicsWorld3D>();
        return world3D != nullptr && !world3D->GetState().worlds.IsEmpty() ? PhysicsWorldKind::ThreeD : PhysicsWorldKind::None;
    }

    float FindUnitsPerMeter(const SceneNode& node) {
        return FindUnitsPerMeter(node.TryGetScene());
    }

    float FindUnitsPerMeter(const Scene* scene) {
        // Not CheckWorldValues(): an editor asks every frame, and there each value out of range is a formatted message
        switch (FindWorldKind(scene)) {
            case PhysicsWorldKind::None:
                break;
            case PhysicsWorldKind::TwoD:
                return TakenUnitsPerMeter(scene->FindSystem<PhysicsWorld2D>()->GetState().worlds.GetRunner()->GetUnitsPerMeter(), PhysicsLimits::kDefaultUnitsPerMeter);
            case PhysicsWorldKind::ThreeD:
                return TakenUnitsPerMeter(scene->FindSystem<PhysicsWorld3D>()->GetState().worlds.GetRunner()->GetUnitsPerMeter(), PhysicsLimits::kDefaultUnitsPerMeter3D);
        }
        return PhysicsLimits::kDefaultUnitsPerMeter;
    }

    Optional<b2Transform> ToBodyPose(const PhysicsBodyInputs& inputs, float unitsPerMeter) {
        const b2Transform pose = ComposePose(inputs);
        const b2Vec2 position{pose.p.x / unitsPerMeter, pose.p.y / unitsPerMeter};
        if (!(std::abs(position.x) <= PhysicsLimits::kMaxMetres && std::abs(position.y) <= PhysicsLimits::kMaxMetres)) {
            return {};
        }
        return b2Transform{position, pose.q};
    }

    Optional<PhysicsBodyPlace> PlaceBodyWithoutWorld(const SceneNode& node, bool dynamic, float unitsPerMeter) {
        const TransformComponent* const transform = node.FindTransform();
        if (transform == nullptr || (dynamic && FindMovingBodyNodeAbove(node) != nullptr)) {
            return {};
        }
        const Optional<PhysicsFrame> above = ComposeAbove(node);
        if (!above) {
            return {};
        }
        const Optional<b2Transform> pose = ToBodyPose(ReadBodyInputs(node, *transform, *above), unitsPerMeter);
        if (!pose) {
            return {};
        }
        return PhysicsBodyPlace{*above, *pose};
    }

    String DescribeBodyRefusal(PhysicsBodyRefusal refusal, const SceneNode& node) {
        switch (refusal) {
            case PhysicsBodyRefusal::None:
                break;
            case PhysicsBodyRefusal::NoTransform:
                return "a body needs a TransformComponent on its node";
            case PhysicsBodyRefusal::UnevenScaleAbove:
                return Format("a scale above the body is not even and positive, or their product is outside {} to {}", PhysicsLimits::kMinScale, PhysicsLimits::kMaxScale);
            case PhysicsBodyRefusal::MovingBodyAbove: {
                const SceneNode* const above = FindMovingBodyNodeAbove(node);
                return Format("a dynamic body under a moving parent is refused: '{}' above it holds a body that is not static", above != nullptr ? PhysicsNodePath(*above) : String());
            }
            case PhysicsBodyRefusal::OutOfReach:
                return Format("the body would stand farther than {} m from the origin of the scene, or its place is not a number", PhysicsLimits::kMaxMetres);
        }
        return {};
    }

    PhysicsJointTargets FindPhysicsJointTargets(SceneNode& root, const JointComponent& joint, String& segmentBuffer) {
        PhysicsJointTargets targets;
        targets.refusalA = FindJointTarget(root, joint.GetBodyA(), segmentBuffer, PhysicsJointRefusal::NoNodeA, PhysicsJointRefusal::NoBodyA, targets.bodyA);
        targets.refusalB = FindJointTarget(root, joint.GetBodyB(), segmentBuffer, PhysicsJointRefusal::NoNodeB, PhysicsJointRefusal::NoBodyB, targets.bodyB);
        if (targets.bodyA != nullptr && targets.bodyA == targets.bodyB) {
            targets.refusalB = PhysicsJointRefusal::SameBody;
        }
        return targets;
    }

    void ReportPhysicsJointRefusal(PhysicsJointRefusal refusal, const JointComponent& joint, ComponentProblems& problems) {
        const auto add = [&problems](StringView field, StringView message) { problems.Add(ContentSeverity::Error, field, message); };
        const auto noNode = [&add](StringView field, const String& path) {
            add(field, path.empty() ? Format("'{}' is empty: it is the path of the node of a body, so no joint is made", field) : Format("'{}' names no node ('{}'): no joint is made", field, path));
        };
        const auto noBody = [&add](StringView field, const String& path) { add(field, Format("the node '{}' of '{}' holds no RigidBodyComponent: no joint is made", path, field)); };
        switch (refusal) {
            case PhysicsJointRefusal::None:
                break;
            case PhysicsJointRefusal::NoNodeA:
                noNode("bodyA", joint.GetBodyA());
                break;
            case PhysicsJointRefusal::NoNodeB:
                noNode("bodyB", joint.GetBodyB());
                break;
            case PhysicsJointRefusal::NoBodyA:
                noBody("bodyA", joint.GetBodyA());
                break;
            case PhysicsJointRefusal::NoBodyB:
                noBody("bodyB", joint.GetBodyB());
                break;
            case PhysicsJointRefusal::SameBody:
                add("bodyB", "'bodyA' and 'bodyB' name the same body: no joint is made");
                break;
            case PhysicsJointRefusal::BadAnchorA:
                add("anchorA", "'anchorA' is not a place the physics world takes: no joint is made");
                break;
            case PhysicsJointRefusal::BadAnchorB:
                add("anchorB", "'anchorB' is not a place the physics world takes: no joint is made");
                break;
            case PhysicsJointRefusal::BadAxis:
                add("axis", "'axis' gives the physics world nothing to turn or slide by: no joint is made");
                break;
        }
    }

    void ReportLeftOutOfCharacter(ComponentProblems& problems) {
        problems.Add(ContentSeverity::Warning, {}, "the collider takes no part: the character of its node takes the shape of the first enabled collider of the node that is no sensor");
    }

    void ReportIgnoredJointSpring3D(ComponentProblems& problems) {
        problems.Add(ContentSeverity::Warning, "enableSpring", "a 3D joint has one motor: with 'enableMotor' on, the spring is ignored");
    }

    String PhysicsNodePath(const SceneNode& node) {
        String path;
        AppendSceneNodePath(path, node);
        return path;
    }

    void LogPhysicsProblems(const IComponent& component, const ComponentProblems& problems) {
        for (const ComponentProblem& problem : problems.GetAll()) {
            if (problem.severity == ContentSeverity::Error) {
                LOG_ERROR("Physics: {} of the node '{}': {}", component.GetTypeMeta().typeName, PhysicsNodePath(component.GetNode()), problem.message);
            } else {
                LOG_WARNING("Physics: {} of the node '{}': {}", component.GetTypeMeta().typeName, PhysicsNodePath(component.GetNode()), problem.message);
            }
        }
    }

}  // namespace BECore
