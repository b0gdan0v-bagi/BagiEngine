#include "PhysicsSensors3D.h"

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/NarrowPhaseQuery.h>
#include <Jolt/Physics/PhysicsSystem.h>
// clang-format on
#include <BECore/Scene/SceneNode.h>
#include <EASTL/algorithm.h>
#include <EASTL/sort.h>
#include <Physics/Components/ColliderComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Jolt/ColliderTag3D.h>
#include <Physics/Jolt/PhysicsContacts3D.h>
#include <Physics/Jolt/PhysicsWorld3DState.h>

namespace BECore {

    namespace {

        /// Above every sub shape id (PhysicsVisitor3D::shape)
        constexpr uint64_t kFirstPartsShape = 1ull << 32;

        /// Gathers the shapes a sensor overlaps that its layer and mask let it see; runs on the thread that asked
        class SensorCollector final : public JPH::CollideShapeCollector {
        public:
            SensorCollector(const JPH::BodyLockInterface& bodies, const ColliderTag3D& sensor, Vector<PhysicsSensorHit3D>& hits) : _bodies(bodies), _sensor(sensor), _hits(hits) {}

            void AddHit(const JPH::CollideShapeResult& result) override {
                const JPH::Body* const body = _bodies.TryGetBody(result.mBodyID2);
                const ColliderTag3D* const tag = body != nullptr ? FindColliderTag3D(*body, result.mSubShapeID2) : nullptr;
                if (tag == nullptr || tag->collider == nullptr) {
                    return;
                }
                // Each must be in the other's mask, as for solid shapes
                if ((_sensor.category & tag->mask) != 0 && (tag->category & _sensor.mask) != 0) {
                    const uint32_t sub = result.mSubShapeID2.GetValue();
                    _hits.push_back({result.mBodyID2.GetIndexAndSequenceNumber(), tag->perCollider ? kFirstPartsShape + tag->serial : sub, sub, tag->collider});
                }
            }

        private:
            const JPH::BodyLockInterface& _bodies;
            const ColliderTag3D& _sensor;
            Vector<PhysicsSensorHit3D>& _hits;
        };

        bool IsBefore(uint32_t body, uint64_t shape, uint32_t otherBody, uint64_t otherShape) {
            return body != otherBody ? body < otherBody : shape < otherShape;
        }

        void AddEnd(PhysicsWorld3DState& state, const PhysicsVisitor3D& visitor) {
            PhysicsContact contact;
            contact.a = visitor.sensor;
            contact.b = visitor.visitor;
            state.contacts[static_cast<size_t>(PhysicsContactKind::SensorEnd)].push_back(eastl::move(contact));
        }

        void EndAll(PhysicsWorld3DState& state, PhysicsColliderRecord3D& record) {
            for (const PhysicsVisitor3D& visitor : record.visitors) {
                AddEnd(state, visitor);
            }
            record.visitors.clear();
        }

        /// The Jolt body of the owner of a sensor that takes part: it has a shape, and a body in the world
        const JPH::Body* FindOwnerBody(const PhysicsWorld3DState& state, const PhysicsColliderRecord3D& record) {
            if (record.sensorShape == nullptr || record.owner == nullptr) {
                return nullptr;
            }
            const PhysicsBodyRecord3D& owner = state.bodies.Get(*record.owner);
            if (owner.refused != PhysicsBodyRefusal::None || owner.body.IsInvalid()) {
                return nullptr;
            }
            const JPH::Body* const body = state.world.GetSystem().GetBodyLockInterfaceNoLock().TryGetBody(owner.body);
            return body != nullptr && body->IsInBroadPhase() ? body : nullptr;
        }

        /// The shapes of other bodies that the sensor of @p record overlaps, one of each, sorted by (body, shape), in `state.sensorHits`
        void FindHits(PhysicsWorld3DState& state, const PhysicsColliderRecord3D& record, const JPH::Body& owner) {
            state.sensorHits.clear();
            const JPH::Shape& shape = *record.sensorShape;
            // The query takes the transform of the shape's centre of mass, and a shape of a body is placed from the body's origin
            const JPH::RMat44 transform = owner.GetWorldTransform() * JPH::Mat44::sTranslation(shape.GetCenterOfMass());
            SensorCollector collector(state.world.GetSystem().GetBodyLockInterfaceNoLock(), *record.tag, state.sensorHits);
            const JPH::IgnoreSingleBodyFilter ignoreOwner(owner.GetID());
            state.world.GetSystem().GetNarrowPhaseQueryNoLock().CollideShape(&shape, JPH::Vec3::sReplicate(1.0f), transform, JPH::CollideShapeSettings(), JPH::RVec3::sZero(), collector,
                                                                             JPH::BroadPhaseLayerFilter(), JPH::ObjectLayerFilter(), ignoreOwner);
            Vector<PhysicsSensorHit3D>& hits = state.sensorHits;
            // The lowest sub shape of several parts stands for them, whatever order the query answered in
            eastl::sort(hits.begin(), hits.end(), [](const PhysicsSensorHit3D& left, const PhysicsSensorHit3D& right) {
                return left.body != right.body || left.shape != right.shape ? IsBefore(left.body, left.shape, right.body, right.shape) : left.sub < right.sub;
            });
            hits.erase(eastl::unique(hits.begin(), hits.end(), [](const PhysicsSensorHit3D& left, const PhysicsSensorHit3D& right) { return left.body == right.body && left.shape == right.shape; }),
                       hits.end());
        }

        /// A visitor for the shape @p hit names, with the sensor's side; false when the shape is not one of the world's
        bool MakeVisitor(const PhysicsWorld3DState& state, const PhysicsColliderRecord3D& record, const PhysicsSensorHit3D& hit, PhysicsVisitor3D& visitor) {
            JPH::SubShapeID sub;
            sub.SetValue(hit.sub);
            if (!FindPhysicsContactSide3D(state, JPH::BodyID(hit.body), sub, visitor.visitor)) {
                return false;
            }
            visitor.body = hit.body;
            visitor.shape = hit.shape;
            visitor.sensor = {IntrusivePtr<ColliderComponent>(record.component), IntrusivePtr<SceneNode>(&record.component->GetNode()), IntrusivePtr<SceneNode>(&record.owner->GetNode()), true};
            return true;
        }

        /// Ends the visitors of @p record that are not in `state.sensorHits` and begins the hits that are not visitors; one that is another collider by now does both
        void Compare(PhysicsWorld3DState& state, PhysicsColliderRecord3D& record) {
            Vector<PhysicsVisitor3D>& kept = state.keptVisitors;
            kept.clear();
            const Vector<PhysicsSensorHit3D>& hits = state.sensorHits;
            const auto begin = [&](const PhysicsSensorHit3D& hit) {
                PhysicsVisitor3D visitor;
                if (MakeVisitor(state, record, hit, visitor)) {
                    PhysicsContact contact;
                    contact.a = visitor.sensor;
                    contact.b = visitor.visitor;
                    state.contacts[static_cast<size_t>(PhysicsContactKind::SensorBegin)].push_back(eastl::move(contact));
                    kept.push_back(eastl::move(visitor));
                }
            };
            size_t at = 0;
            size_t next = 0;
            while (at < record.visitors.size() || next < hits.size()) {
                if (next == hits.size() || (at < record.visitors.size() && IsBefore(record.visitors[at].body, record.visitors[at].shape, hits[next].body, hits[next].shape))) {
                    AddEnd(state, record.visitors[at++]);
                } else if (at == record.visitors.size() || IsBefore(hits[next].body, hits[next].shape, record.visitors[at].body, record.visitors[at].shape)) {
                    begin(hits[next++]);
                } else if (record.visitors[at].visitor.collider.Get() == hits[next].collider) {
                    kept.push_back(eastl::move(record.visitors[at++]));
                    ++next;
                } else {
                    AddEnd(state, record.visitors[at++]);
                    begin(hits[next++]);
                }
            }
            record.visitors.swap(kept);
            kept.clear();
        }

    }  // namespace

    void UpdatePhysicsSensors3D(PhysicsWorld3DState& state) {
        for (const PhysicsVisitor3D& visitor : state.pendingSensorEnds) {
            AddEnd(state, visitor);
        }
        state.pendingSensorEnds.clear();
        for (PhysicsColliderRecord3D& record : state.colliders.GetAll()) {
            if (record.sensorShape == nullptr && record.visitors.empty()) {
                continue;
            }
            const JPH::Body* const owner = FindOwnerBody(state, record);
            if (owner == nullptr) {
                EndAll(state, record);
                continue;
            }
            // A sensor moved to another body starts with nothing in it
            if (!record.visitors.empty() && record.visitors.front().sensor.bodyNode.Get() != &record.owner->GetNode()) {
                EndAll(state, record);
            }
            FindHits(state, record, *owner);
            Compare(state, record);
        }
    }

    void EndPhysicsSensorVisitors3D(PhysicsWorld3DState& state, PhysicsColliderRecord3D& record) {
        for (PhysicsVisitor3D& visitor : record.visitors) {
            state.pendingSensorEnds.push_back(eastl::move(visitor));
        }
        record.visitors.clear();
    }

    void ClearPhysicsSensors3D(PhysicsWorld3DState& state) {
        state.pendingSensorEnds.clear();
        state.sensorHits.clear();
        state.keptVisitors.clear();
    }

}  // namespace BECore
