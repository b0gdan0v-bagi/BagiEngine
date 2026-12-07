#include "PhysicsRules.h"

#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodePath.h>
#include <Physics/Components/ColliderComponent.h>
#include <Physics/Components/PhysicsWorld2DComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Internal/PhysicsPose.h>
#include <Physics/Internal/PhysicsWorld2DState.h>
#include <Physics/PhysicsWorld2D.h>
#include <cmath>

namespace BECore {

    namespace {

        /// @p value between @p least and @p most, @p fallback for one that is not a number
        float CheckValue(float value, float least, float most, float fallback, StringView field, ComponentProblems& problems) {
            const float taken = !std::isfinite(value) ? fallback : eastl::clamp(value, least, most);
            if (!(taken == value)) {
                problems.Add(ContentSeverity::Error, field, Format("'{}' is {}, outside what the physics world takes ({} to {}): it is taken as {}", field, value, least, most, taken));
            }
            return taken;
        }

        float CheckDensity(float density, ComponentProblems& problems) {
            const float least = density > 0.0f ? PhysicsLimits::kMinDensity : 0.0f;
            return CheckValue(density, least, PhysicsLimits::kMaxDensity, 1.0f, "density", problems);
        }

    }  // namespace

    PhysicsWorldValues CheckWorldValues(const PhysicsWorld2DComponent& component, ComponentProblems& problems) {
        PhysicsWorldValues values;
        const Vec3 gravity = component.GetGravity();
        values.gravity.x = CheckValue(gravity.x, -PhysicsLimits::kMaxGravity, PhysicsLimits::kMaxGravity, 0.0f, "gravity", problems);
        values.gravity.y = CheckValue(gravity.y, -PhysicsLimits::kMaxGravity, PhysicsLimits::kMaxGravity, PhysicsLimits::kDefaultGravity, "gravity", problems);
        // Not above 0 is no scale at all, where one past a bound is that bound
        const float units = component.GetUnitsPerMeter();
        if (units > 0.0f) {
            values.unitsPerMeter = CheckValue(units, PhysicsLimits::kMinUnitsPerMeter, PhysicsLimits::kMaxUnitsPerMeter, PhysicsLimits::kDefaultUnitsPerMeter, "unitsPerMeter", problems);
        } else {
            problems.Add(ContentSeverity::Error, "unitsPerMeter", Format("'unitsPerMeter' is {}, not above 0: it is taken as {}", units, values.unitsPerMeter));
        }
        const int32_t subSteps = component.GetSubSteps();
        values.subSteps = eastl::clamp(subSteps, PhysicsLimits::kMinSubSteps, PhysicsLimits::kMaxSubSteps);
        if (values.subSteps != subSteps) {
            problems.Add(ContentSeverity::Error, "subSteps",
                         Format("'subSteps' is {}, outside {} to {}: it is taken as {}", subSteps, PhysicsLimits::kMinSubSteps, PhysicsLimits::kMaxSubSteps, values.subSteps));
        }
        const float mostSpeed = PhysicsLimits::kMaxSpeed * values.unitsPerMeter;
        const float hitSpeed = CheckValue(component.GetHitSpeedThreshold(), 0.0f, mostSpeed, PhysicsLimits::kDefaultHitSpeed, "hitSpeedThreshold", problems);
        values.hitSpeedThreshold = hitSpeed / values.unitsPerMeter;
        return values;
    }

    b2Vec2 CheckLinearVelocity(const Vec3& velocity, float unitsPerMeter, ComponentProblems& problems) {
        const float most = PhysicsLimits::kMaxSpeed * unitsPerMeter;
        const float x = CheckValue(velocity.x, -most, most, 0.0f, "linearVelocity", problems);
        const float y = CheckValue(velocity.y, -most, most, 0.0f, "linearVelocity", problems);
        return {x / unitsPerMeter, y / unitsPerMeter};
    }

    float CheckAngularVelocity(const Vec3& velocity, ComponentProblems& problems) {
        return CheckValue(velocity.z, -PhysicsLimits::kMaxAngularSpeed, PhysicsLimits::kMaxAngularSpeed, 0.0f, "angularVelocity", problems);
    }

    float CheckLinearDamping(float damping, ComponentProblems& problems) {
        return CheckValue(damping, 0.0f, PhysicsLimits::kMaxDamping, 0.0f, "linearDamping", problems);
    }

    float CheckAngularDamping(float damping, ComponentProblems& problems) {
        return CheckValue(damping, 0.0f, PhysicsLimits::kMaxDamping, 0.0f, "angularDamping", problems);
    }

    float CheckGravityScale(float scale, ComponentProblems& problems) {
        return CheckValue(scale, -PhysicsLimits::kMaxGravityScale, PhysicsLimits::kMaxGravityScale, 1.0f, "gravityScale", problems);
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

    PhysicsMaterial CheckMaterial(const ColliderComponent& component, ComponentProblems& problems) {
        PhysicsMaterial material;
        material.density = CheckDensity(component.GetDensity(), problems);
        material.friction = CheckValue(component.GetFriction(), 0.0f, PhysicsLimits::kMaxFriction, 0.0f, "friction", problems);
        material.restitution = CheckValue(component.GetRestitution(), 0.0f, PhysicsLimits::kMaxRestitution, 0.0f, "restitution", problems);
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

    const SceneNode* FindMovingBodyNodeAbove(const SceneNode& node) {
        for (const SceneNode* above = node.GetParent(); above != nullptr; above = above->GetParent()) {
            const RigidBodyComponent* const body = FindBodyComponent(*above);
            if (body != nullptr && body->GetBodyType() != RigidBodyType::Static) {
                return above;
            }
        }
        return nullptr;
    }

    float FindUnitsPerMeter(const SceneNode& node) {
        const Scene* const scene = node.TryGetScene();
        const PhysicsWorld2D* const world = scene != nullptr ? scene->FindSystem<PhysicsWorld2D>() : nullptr;
        if (world == nullptr || world->GetState().worlds.empty()) {
            return PhysicsLimits::kDefaultUnitsPerMeter;
        }
        ComponentProblems ignored;  // the world component reports its own
        return CheckWorldValues(*world->GetState().worlds.front(), ignored).unitsPerMeter;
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
