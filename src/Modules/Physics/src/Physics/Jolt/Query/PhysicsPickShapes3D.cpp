// The colliders of a 3D world as a pick of the scene meets them (`Physics/Jolt/Query/CLAUDE.md`, "Pick")

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/Shape.h>
// clang-format on
#include <BECore/Math/Ray3.h>
#include <BECore/Scene/Scene.h>
#include <Physics/Components/ColliderComponent.h>
#include <Physics/Components/PhysicsWorld3DComponent.h>
#include <Physics/Internal/PhysicsRules.h>
#include <Physics/Jolt/PhysicsColliderShapes3D.h>
#include <Physics/Jolt/PhysicsWorld3DState.h>
#include <Physics/PhysicsWorld3D.h>

namespace BECore {

    namespace {

        /// The parameter at which @p ray enters @p placed before @p reach. A mesh is met from the side its triangles face alone
        Optional<float> EnterShape(const PhysicsPlacedShape3D& placed, const Ray3& ray, float reach, float unitsPerMeter) {
            // Jolt takes a ray in the space of the shape, measured from its centre of mass
            const JPH::Quat back = placed.pose.rotation.Conjugated();
            const JPH::Vec3 origin = back * (ToJolt(ray.origin) / unitsPerMeter - placed.pose.position) - placed.shape->GetCenterOfMass();
            const JPH::Vec3 segment = back * (ToJolt(ray.direction) * (reach / unitsPerMeter));
            JPH::ClosestHitCollisionCollector<JPH::CastRayCollector> closest;
            placed.shape->CastRay(JPH::RayCast(origin, segment), JPH::RayCastSettings(), JPH::SubShapeIDCreator(), closest);
            if (!closest.HadHit()) {
                return {};
            }
            return closest.mHit.mFraction * reach;
        }

    }  // namespace

    void PhysicsWorld3D::VisitPickShapes(FunctionRef<void(const IComponent&)> visit) {
        if (FindWorldKind(&_scene) != PhysicsWorldKind::ThreeD) {
            return;
        }
        for (const PhysicsColliderRecord3D& record : _state->colliders.GetAll()) {
            if (record.component != nullptr) {
                visit(*record.component);
            }
        }
        // After the visits, so that what they made is in
        PrunePhysicsPreview3D(*_state);
    }

    Optional<ScenePickShape> PhysicsWorld3D::FindPickShape(const IComponent& component, const Ray3& ray, float reach) {
        // Cast<T>() of the reflection takes the exact class alone, and every collider is of a class of its own
        const ColliderComponent* const collider = dynamic_cast<const ColliderComponent*>(&component);
        if (collider == nullptr || collider->TryGetScene() != &_scene || FindWorldKind(&_scene) != PhysicsWorldKind::ThreeD) {
            return {};
        }
        PhysicsWorld3DState& state = *_state;
        ComponentProblems ignored;  // the world component reports its own
        const float unitsPerMeter = state.world.IsBuilt() ? state.built.unitsPerMeter : CheckWorld3DValues(*state.worlds.GetRunner(), ignored).unitsPerMeter;
        const Optional<PhysicsPlacedShape3D> placed = PlaceColliderShape3D(state, state.colliders.Get(*collider), unitsPerMeter);
        if (!placed) {
            return {};
        }
        return ScenePickShape{collider->IsSensor(), EnterShape(*placed, ray, reach, unitsPerMeter)};
    }

}  // namespace BECore
