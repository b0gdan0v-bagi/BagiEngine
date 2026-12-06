#include "PhysicsColliderSync.h"

#include <BECore/Scene/SceneNode.h>
#include <Physics/Components/ColliderComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Internal/PhysicsWorld2DState.h>
#include <box2d/box2d.h>

namespace BECore {

    namespace {

        void Report(PhysicsColliderRecord& record, const ComponentProblems& problems) {
            const bool found = !problems.GetAll().empty();
            if (found && !record.reported) {
                LogPhysicsProblems(*record.component, problems);
            }
            record.reported = found;
        }

        void MakeShape(PhysicsWorld2DState& state, PhysicsColliderRecord& record, b2BodyId body) {
            const ColliderComponent& component = *record.component;
            ComponentProblems problems;
            const PhysicsMaterial material = CheckMaterial(component, problems);
            ColliderShapeBuilder builder(record.built, problems);
            if (CheckOffset(component.GetOffset(), problems)) {
                component.BuildShape(builder);
            }
            Report(record, problems);

            b2ShapeDef definition = b2DefaultShapeDef();
            definition.density = material.density;
            definition.material.friction = material.friction;
            definition.material.restitution = material.restitution;
            definition.isSensor = component.IsSensor();
            definition.filter.categoryBits = state.layers.GetBit(component.GetCollisionLayer());
            definition.filter.maskBits = state.layers.GetMask(component.GetCollisionMask());
            definition.userData = record.component;

            const ColliderGeometry& geometry = builder.GetGeometry();
            switch (geometry.kind) {
                case ColliderShapeKind::None:
                    break;
                case ColliderShapeKind::Circle:
                    record.shape = b2CreateCircleShape(body, &definition, &geometry.circle);
                    break;
                case ColliderShapeKind::Polygon:
                    record.shape = b2CreatePolygonShape(body, &definition, &geometry.polygon);
                    break;
            }
        }

        void Sync(PhysicsWorld2DState& state, PhysicsColliderRecord& record) {
            const ColliderComponent& component = *record.component;
            PhysicsBodyRecord* const owner = record.owner != nullptr ? &state.bodies.Get(*record.owner) : nullptr;
            if (owner == nullptr || !component.IsEnabled() || !b2Body_IsValid(owner->body)) {
                if (DestroyPhysicsShape(record) && owner != nullptr) {
                    owner->wake = true;
                }
                record.stale = true;
                return;
            }
            const Optional<ColliderPlacement> placement = PlaceCollider(record.owner->GetNode(), owner->seen.above, component.GetNode(), component.GetOffset(), state.unitsPerMeter);
            if (!placement) {
                owner->wake |= DestroyPhysicsShape(record);
                record.stale = true;
                // Asked at every step while it lasts, which then allocates nothing
                if (!record.reported) {
                    ComponentProblems problems;
                    problems.Add(ContentSeverity::Error, {}, "a scale between the body and the collider is not even and positive: no shape is made");
                    Report(record, problems);
                }
                return;
            }
            if (!record.stale && B2_ID_EQUALS(record.builtOn, owner->body) && *placement == record.built) {
                return;
            }
            DestroyPhysicsShape(record);
            record.stale = false;
            record.builtOn = owner->body;
            record.built = *placement;
            MakeShape(state, record, owner->body);
            owner->wake = true;
        }

    }  // namespace

    bool DestroyPhysicsShape(PhysicsColliderRecord& record) {
        const bool made = b2Shape_IsValid(record.shape);
        if (made) {
            b2DestroyShape(record.shape, true);
        }
        record.shape = b2_nullShapeId;
        return made;
    }

    void SyncPhysicsColliders(PhysicsWorld2DState& state) {
        for (PhysicsColliderRecord& record : state.colliders.GetAll()) {
            Sync(state, record);
        }
    }

}  // namespace BECore
