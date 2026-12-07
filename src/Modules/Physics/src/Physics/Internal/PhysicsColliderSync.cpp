#include "PhysicsColliderSync.h"

#include <BECore/Scene/SceneNode.h>
#include <Physics/Components/ColliderComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Internal/PhysicsContactSync.h>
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

        /// A chain takes the surface, the filter, the owner and the sensor events of @p shape; it has no density and is no sensor
        b2ChainId MakeChain(b2BodyId body, const b2ShapeDef& shape, const ColliderGeometry& geometry) {
            b2ChainDef definition = b2DefaultChainDef();
            definition.points = geometry.chain.data();
            definition.pointCount = static_cast<int32_t>(geometry.chain.size());
            definition.isLoop = geometry.loop;
            if (!geometry.loop) {
                definition.ghost1 = geometry.ghost1;
                definition.ghost2 = geometry.ghost2;
            }
            definition.materials = &shape.material;
            definition.materialCount = 1;
            definition.filter = shape.filter;
            definition.userData = shape.userData;
            // Box2D leaves the contact and hit events of a chain off: the other shape of a touch asks for them
            definition.enableSensorEvents = shape.enableSensorEvents;
            return b2CreateChain(body, &definition);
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
            // On for every shape: the contacts of a step are complete whoever asks, and a sensor sees only a shape that has its events on
            definition.enableContactEvents = true;
            definition.enableHitEvents = true;
            definition.enableSensorEvents = true;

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
                case ColliderShapeKind::Capsule:
                    record.shape = b2CreateCapsuleShape(body, &definition, &geometry.capsule);
                    break;
                case ColliderShapeKind::Chain:
                    record.chain = MakeChain(body, definition, geometry);
                    break;
            }
        }

        void Sync(PhysicsWorld2DState& state, PhysicsColliderRecord& record) {
            const ColliderComponent& component = *record.component;
            PhysicsBodyRecord* const owner = record.owner != nullptr ? &state.bodies.Get(*record.owner) : nullptr;
            if (owner == nullptr || !component.IsEnabled() || !b2Body_IsValid(owner->body)) {
                if (DestroyPhysicsShape(state, record) && owner != nullptr) {
                    owner->wake = true;
                }
                record.stale = true;
                return;
            }
            Optional<ColliderPlacement> placement = PlaceCollider(record.owner->GetNode(), owner->seen.above, component.GetNode(), component.GetOffset(), state.unitsPerMeter);
            if (!placement) {
                owner->wake |= DestroyPhysicsShape(state, record);
                record.stale = true;
                // Asked at every step while it lasts, which then allocates nothing
                if (!record.reported) {
                    ComponentProblems problems;
                    problems.Add(ContentSeverity::Error, {}, "a scale between the body and the collider is not even and positive: no shape is made");
                    Report(record, problems);
                }
                return;
            }
            placement->onDynamicBody = b2Body_GetType(owner->body) == b2_dynamicBody;
            if (!record.stale && B2_ID_EQUALS(record.builtOn, owner->body) && *placement == record.built) {
                return;
            }
            DestroyPhysicsShape(state, record);
            record.stale = false;
            record.builtOn = owner->body;
            record.built = *placement;
            MakeShape(state, record, owner->body);
            owner->wake = true;
        }

    }  // namespace

    bool DestroyPhysicsShape(PhysicsWorld2DState& state, PhysicsColliderRecord& record) {
        const bool shape = b2Shape_IsValid(record.shape);
        if (shape) {
            KeepPhysicsShape(state, record.shape);
            b2DestroyShape(record.shape, true);
        }
        const bool chain = b2Chain_IsValid(record.chain);
        if (chain) {
            KeepPhysicsChain(state, record.chain);
            b2DestroyChain(record.chain);
        }
        record.shape = b2_nullShapeId;
        record.chain = b2_nullChainId;
        return shape || chain;
    }

    void SyncPhysicsColliders(PhysicsWorld2DState& state) {
        for (PhysicsColliderRecord& record : state.colliders.GetAll()) {
            Sync(state, record);
        }
    }

}  // namespace BECore
