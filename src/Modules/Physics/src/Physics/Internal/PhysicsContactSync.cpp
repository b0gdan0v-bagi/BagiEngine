#include "PhysicsContactSync.h"

#include <BECore/Scene/SceneNode.h>
#include <EASTL/sort.h>
#include <Events/InputEvents.h>
#include <Physics/Components/ColliderComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Internal/PhysicsWorld2DState.h>
#include <box2d/box2d.h>

namespace BECore {

    namespace {

        /// Ends ahead of begins, so that what counts its touches stays right when a shape that was made anew ends and begins one in one step
        constexpr Array kSendOrder{PhysicsContactKind::EndTouch, PhysicsContactKind::SensorEnd, PhysicsContactKind::BeginTouch, PhysicsContactKind::SensorBegin, PhysicsContactKind::Hit};
        static_assert(kSendOrder.size() == EnumUtils<PhysicsContactKind>::Count());

        /// Whether the collider of @p side may still send anything for its contacts, the event and the actions alike
        bool IsListening(const PhysicsContactSide& side) {
            const ColliderComponent& collider = *side.collider;
            // A component keeps its node in a subtree that was removed, so the node is asked whether it is still in the tree
            return collider.IsEnabled() && collider.TryGetNode() == side.node.Get() && side.node->TryGetScene() != nullptr;
        }

        /// The action @p collider names for a contact of @p kind, empty for none
        PoolString FindAction(const ColliderComponent& collider, PhysicsContactKind kind, float approachSpeed) {
            switch (kind) {
                case PhysicsContactKind::BeginTouch:
                case PhysicsContactKind::SensorBegin:
                    return collider.GetEnterAction();
                case PhysicsContactKind::EndTouch:
                case PhysicsContactKind::SensorEnd:
                    return collider.GetExitAction();
                case PhysicsContactKind::Hit:
                    // A minimum that is not a number fails the comparison, so nothing fires
                    return approachSpeed >= collider.GetHitActionMinSpeed() ? collider.GetHitAction() : PoolString{};
            }
            return {};
        }

        bool WantsContact(const ColliderComponent& collider, PhysicsContactKind kind, float approachSpeed) {
            return collider.ReportsContacts() || !FindAction(collider, kind, approachSpeed).Empty();
        }

        /// The event of @p self, then its action. A handler of the first may remove anything, so the side is asked again before the second
        void SendToSide(FunctionRef<bool()> current, PhysicsContactKind kind, const PhysicsContactSide& self, const PhysicsContactSide& other, const Vec3& point, const Vec3& normal,
                        float approachSpeed) {
            if (current() && self.collider->ReportsContacts() && IsListening(self)) {
                PhysicsContactEvent::Emit(kind, self, other, point, normal, approachSpeed);
            }
            if (!current() || !IsListening(self)) {
                return;
            }
            const PoolString action = FindAction(*self.collider, kind, approachSpeed);
            if (!action.Empty()) {
                InputEvents::ActionEvent::Emit(action, other.bodyNode->GetName());
            }
        }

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

    }  // namespace

    void KeepPhysicsShape(PhysicsWorld2DState& state, b2ShapeId shape) {
        state.lostShapes.push_back({b2StoreShapeId(shape), ReadSide(shape)});
    }

    void KeepPhysicsChain(PhysicsWorld2DState& state, b2ChainId chain) {
        state.shapeScratch.resize(static_cast<size_t>(b2Chain_GetSegmentCount(chain)));
        const int32_t count = b2Chain_GetSegments(chain, state.shapeScratch.data(), static_cast<int32_t>(state.shapeScratch.size()));
        for (int32_t i = 0; i < count; ++i) {
            KeepPhysicsShape(state, state.shapeScratch[i]);
        }
    }

    void KeepPhysicsBodyShapes(PhysicsWorld2DState& state, b2BodyId body) {
        state.shapeScratch.resize(static_cast<size_t>(b2Body_GetShapeCount(body)));
        const int32_t count = b2Body_GetShapes(body, state.shapeScratch.data(), static_cast<int32_t>(state.shapeScratch.size()));
        for (int32_t i = 0; i < count; ++i) {
            KeepPhysicsShape(state, state.shapeScratch[i]);
        }
    }

    void ReadPhysicsContacts(PhysicsWorld2DState& state) {
        for (Vector<PhysicsContact>& contacts : state.contacts) {
            contacts.clear();
        }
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
        for (Vector<PhysicsContact>& contacts : state.contacts) {
            contacts.clear();
        }
        state.lostShapes.clear();
    }

    void SendPhysicsContacts(const PhysicsWorld2DState& state) {
        const uint64_t step = state.stepCount;
        // A step made by a handler sends its own contacts, and a world that was dropped has none to send
        const auto current = [&state, step]() { return B2_IS_NON_NULL(state.world) && state.stepCount == step; };
        for (const PhysicsContactKind kind : kSendOrder) {
            const bool sensorKind = kind == PhysicsContactKind::SensorBegin || kind == PhysicsContactKind::SensorEnd;
            const Vector<PhysicsContact>& contacts = state.contacts[static_cast<size_t>(kind)];
            for (size_t i = 0; current() && i < contacts.size(); ++i) {
                if (!WantsContact(*contacts[i].a.collider, kind, contacts[i].approachSpeed) && !WantsContact(*contacts[i].b.collider, kind, contacts[i].approachSpeed)) {
                    continue;
                }
                // A copy: a handler may empty the arrays while an event is out
                const PhysicsContact contact = contacts[i];
                SendToSide(current, kind, contact.a, contact.b, contact.point, contact.normal, contact.approachSpeed);
                // A sensor that sees a sensor is seen by it too, in an entry of its own, which is where the second one is told
                if (!(sensorKind && contact.b.sensor)) {
                    const Vec3 normal{-contact.normal.x, -contact.normal.y, -contact.normal.z};
                    SendToSide(current, kind, contact.b, contact.a, contact.point, normal, contact.approachSpeed);
                }
            }
        }
    }

}  // namespace BECore
