#include "PhysicsContactSync.h"

#include <BECore/Scene/SceneNode.h>
#include <EASTL/sort.h>
#include <Physics/Components/ColliderComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Internal/PhysicsContactSend.h>
#include <Physics/Internal/PhysicsWorld2DState.h>
#include <box2d/box2d.h>

namespace BECore {

    namespace {

        /// Who a live shape is: its component is attached for as long as the shape is there
        PhysicsContactSide ReadSide(b2ShapeId shape) {
            ColliderComponent* const collider = static_cast<ColliderComponent*>(b2Shape_GetUserData(shape));
            const RigidBodyComponent* const body = static_cast<const RigidBodyComponent*>(b2Body_GetUserData(b2Shape_GetBody(shape)));
            return {IntrusivePtr<ColliderComponent>(collider), IntrusivePtr<SceneNode>(&collider->GetNode()), IntrusivePtr<SceneNode>(&body->GetNode()), b2Shape_IsSensor(shape)};
        }

        /// False for an id that is neither alive nor kept
        bool FindSide(const PhysicsWorld2DState& state, b2ShapeId shape, PhysicsContactSide& side) {
            if (b2Shape_IsValid(shape)) {
                side = ReadSide(shape);
                return true;
            }
            const uint64_t id = b2StoreShapeId(shape);
            const auto found = eastl::lower_bound(state.lostShapes.begin(), state.lostShapes.end(), id, [](const PhysicsLostShape& lost, uint64_t key) { return lost.id < key; });
            if (found == state.lostShapes.end() || found->id != id) {
                return false;
            }
            side = found->side;
            return true;
        }

        void Add(PhysicsWorld2DState& state, PhysicsContactKind kind, b2ShapeId shapeA, b2ShapeId shapeB, const Vec3& point = {}, const Vec3& normal = {}, float approachSpeed = 0.0f) {
            PhysicsContact contact;
            const bool found = FindSide(state, shapeA, contact.a) && FindSide(state, shapeB, contact.b);
            EXPECT(found, "a contact names a shape that was destroyed and not kept");
            if (!found) {
                return;
            }
            contact.point = point;
            contact.normal = normal;
            contact.approachSpeed = approachSpeed;
            state.contacts[static_cast<size_t>(kind)].push_back(eastl::move(contact));
        }

        void AddBegin(PhysicsWorld2DState& state, const b2ContactBeginTouchEvent& event) {
            Vec3 point;
            Vec3 normal;
            const b2ContactData data = b2Contact_IsValid(event.contactId) ? b2Contact_GetData(event.contactId) : b2ContactData{};
            const b2Manifold& manifold = data.manifold;
            if (manifold.pointCount > 0) {
                // The anchors are older than the solve, so a body that has not moved gives the exact place
                const b2BodyId bodyA = b2Shape_GetBody(data.shapeIdA);
                const b2BodyId bodyB = b2Shape_GetBody(data.shapeIdB);
                const bool useB = b2Body_GetType(bodyA) != b2_staticBody && b2Body_GetType(bodyB) == b2_staticBody;
                b2Vec2 anchor{0.0f, 0.0f};
                for (int32_t i = 0; i < manifold.pointCount; ++i) {
                    anchor = b2Add(anchor, useB ? manifold.points[i].anchorB : manifold.points[i].anchorA);
                }
                const b2Vec2 centre = b2ToVec2(b2Body_GetWorldCenter(useB ? bodyB : bodyA));
                const b2Vec2 place = b2Add(centre, b2MulSV(1.0f / static_cast<float>(manifold.pointCount), anchor));
                point = {place.x * state.unitsPerMeter, place.y * state.unitsPerMeter, 0.0f};
                normal = {manifold.normal.x, manifold.normal.y, 0.0f};
            }
            Add(state, PhysicsContactKind::BeginTouch, event.shapeIdA, event.shapeIdB, point, normal);
        }

        /// Keeps the shapes, @p count at most, that @p fill writes and counts
        template <typename TFill>
        void KeepFilledShapes(PhysicsWorld2DState& state, int32_t count, const TFill& fill) {
            state.shapeScratch.resize(static_cast<size_t>(count));
            const int32_t filled = fill(state.shapeScratch.data(), count);
            for (int32_t i = 0; i < filled; ++i) {
                KeepPhysicsShape(state, state.shapeScratch[i]);
            }
        }

        void ClearContactArrays(PhysicsWorld2DState& state) {
            for (Vector<PhysicsContact>& contacts : state.contacts) {
                contacts.clear();
            }
        }

    }  // namespace

    void KeepPhysicsShape(PhysicsWorld2DState& state, b2ShapeId shape) {
        state.lostShapes.push_back({b2StoreShapeId(shape), ReadSide(shape)});
    }

    void KeepPhysicsChain(PhysicsWorld2DState& state, b2ChainId chain) {
        KeepFilledShapes(state, b2Chain_GetSegmentCount(chain), [chain](b2ShapeId* shapes, int32_t capacity) { return b2Chain_GetSegments(chain, shapes, capacity); });
    }

    void KeepPhysicsBodyShapes(PhysicsWorld2DState& state, b2BodyId body) {
        KeepFilledShapes(state, b2Body_GetShapeCount(body), [body](b2ShapeId* shapes, int32_t capacity) { return b2Body_GetShapes(body, shapes, capacity); });
    }

    void ReadPhysicsContacts(PhysicsWorld2DState& state) {
        ClearContactArrays(state);
        eastl::sort(state.lostShapes.begin(), state.lostShapes.end(), [](const PhysicsLostShape& left, const PhysicsLostShape& right) { return left.id < right.id; });
        const float units = state.unitsPerMeter;

        const b2ContactEvents touches = b2World_GetContactEvents(state.world);
        for (int32_t i = 0; i < touches.beginCount; ++i) {
            AddBegin(state, touches.beginEvents[i]);
        }
        for (int32_t i = 0; i < touches.endCount; ++i) {
            Add(state, PhysicsContactKind::EndTouch, touches.endEvents[i].shapeIdA, touches.endEvents[i].shapeIdB);
        }
        for (int32_t i = 0; i < touches.hitCount; ++i) {
            const b2ContactHitEvent& hit = touches.hitEvents[i];
            const b2Vec2 place = b2ToVec2(hit.point);
            Add(state, PhysicsContactKind::Hit, hit.shapeIdA, hit.shapeIdB, {place.x * units, place.y * units, 0.0f}, {hit.normal.x, hit.normal.y, 0.0f}, hit.approachSpeed * units);
        }

        const b2SensorEvents sensors = b2World_GetSensorEvents(state.world);
        for (int32_t i = 0; i < sensors.beginCount; ++i) {
            Add(state, PhysicsContactKind::SensorBegin, sensors.beginEvents[i].sensorShapeId, sensors.beginEvents[i].visitorShapeId);
        }
        for (int32_t i = 0; i < sensors.endCount; ++i) {
            Add(state, PhysicsContactKind::SensorEnd, sensors.endEvents[i].sensorShapeId, sensors.endEvents[i].visitorShapeId);
        }
        state.lostShapes.clear();
    }

    void ClearPhysicsContacts(PhysicsWorld2DState& state) {
        ClearContactArrays(state);
        state.lostShapes.clear();
    }

    void SendPhysicsContacts(const PhysicsWorld2DState& state) {
        const uint64_t step = state.stepCount;
        // A step made by a handler sends its own contacts, and a world that was dropped has none to send
        SendPhysicsContacts(state.contacts, [&state, step]() { return B2_IS_NON_NULL(state.world) && state.stepCount == step; });
    }

}  // namespace BECore
