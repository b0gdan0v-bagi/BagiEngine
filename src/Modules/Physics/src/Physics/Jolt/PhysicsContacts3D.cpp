#include "PhysicsContacts3D.h"

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/PhysicsSystem.h>
// clang-format on
#include <BECore/Scene/SceneNode.h>
#include <EASTL/algorithm.h>
#include <EASTL/sort.h>
#include <Physics/Components/ColliderComponent.h>
#include <Physics/Jolt/ColliderTag3D.h>
#include <Physics/Jolt/PhysicsPose3D.h>
#include <Physics/Jolt/PhysicsWorld3DState.h>

namespace BECore {

    namespace {

        const JPH::Body* FindBody(const PhysicsWorld3DState& state, uint32_t id) {
            return state.world.GetSystem().GetBodyLockInterfaceNoLock().TryGetBody(JPH::BodyID(id));
        }

        /// A body that fell asleep: Jolt says it lost its contacts then (`ContactListener::OnContactRemoved`), but they are still there
        bool IsAsleep(const JPH::Body* body) {
            return body != nullptr && !body->IsStatic() && !body->IsActive();
        }

        Vector<PhysicsTouch3D>::iterator FindTouch(Vector<PhysicsTouch3D>& touching, const PhysicsPairKey3D& key) {
            const auto found = eastl::lower_bound(touching.begin(), touching.end(), key, [](const PhysicsTouch3D& touch, const PhysicsPairKey3D& wanted) { return touch.key < wanted; });
            return found != touching.end() && found->key == key ? found : touching.end();
        }

        void Add(PhysicsWorld3DState& state, PhysicsContactKind kind, const PhysicsContactSide& a, const PhysicsContactSide& b, const Vec3& point = {}, const Vec3& normal = {},
                 float approachSpeed = 0.0f) {
            PhysicsContact contact;
            contact.a = a;
            contact.b = b;
            contact.point = point;
            contact.normal = normal;
            contact.approachSpeed = approachSpeed;
            state.contacts[static_cast<size_t>(kind)].push_back(eastl::move(contact));
        }

        /// Takes the pairs Jolt says it lost: a pair that is not in the world's touching list is one that ended already
        void ReadEnds(PhysicsWorld3DState& state) {
            bool ended = false;
            for (const PhysicsRawContact3D& noted : state.noted) {
                if (noted.kind != PhysicsRawContactKind::Removed) {
                    continue;
                }
                const auto found = FindTouch(state.touching, noted.key);
                if (found == state.touching.end() || found->ended) {
                    continue;
                }
                if (IsAsleep(FindBody(state, noted.key.body1)) || IsAsleep(FindBody(state, noted.key.body2))) {
                    continue;
                }
                found->ended = true;
                ended = true;
                Add(state, PhysicsContactKind::EndTouch, found->a, found->b);
            }
            if (ended) {
                state.touching.erase(eastl::remove_if(state.touching.begin(), state.touching.end(), [](const PhysicsTouch3D& touch) { return touch.ended; }), state.touching.end());
            }
        }

        /// Begins and hits of what the listener noted; those of one pair are one, with the place of the first and the fastest approach
        void ReadBegins(PhysicsWorld3DState& state) {
            const float units = state.built.unitsPerMeter;
            const float hitSpeed = state.built.hitSpeedThreshold;
            state.begun.clear();
            const size_t count = state.noted.size();
            for (size_t first = 0; first < count;) {
                const PhysicsRawContact3D& noted = state.noted[first];
                float approach = noted.approachSpeed;
                for (++first; first < count && state.noted[first].key == noted.key; ++first) {
                    approach = eastl::max(approach, state.noted[first].approachSpeed);
                }
                if (noted.kind == PhysicsRawContactKind::Removed) {
                    continue;
                }
                const auto found = FindTouch(state.touching, noted.key);
                const bool begins = found == state.touching.end();
                PhysicsTouch3D fresh;
                if (begins) {
                    fresh.key = noted.key;
                    if (!FindPhysicsContactSide3D(state, noted.body1, noted.sub1, fresh.a) || !FindPhysicsContactSide3D(state, noted.body2, noted.sub2, fresh.b)) {
                        continue;
                    }
                }
                const PhysicsTouch3D& touch = begins ? fresh : *found;
                const Vec3 point = ToVec3(noted.point) * units;
                const Vec3 normal = ToVec3(noted.normal);
                if (begins) {
                    fresh.point = point;
                    fresh.normal = normal;
                    Add(state, PhysicsContactKind::BeginTouch, touch.a, touch.b, point, normal);
                }
                // A pair at rest is pressed together by gravity alone, so a threshold of 0 would call every touch a hit
                if (approach > 0.0f && approach >= hitSpeed) {
                    Add(state, PhysicsContactKind::Hit, touch.a, touch.b, point, normal, approach * units);
                }
                if (begins) {
                    state.begun.push_back(eastl::move(fresh));
                }
            }
            if (state.begun.empty()) {
                return;
            }
            for (PhysicsTouch3D& touch : state.begun) {
                state.touching.push_back(eastl::move(touch));
            }
            state.begun.clear();
            eastl::sort(state.touching.begin(), state.touching.end(), [](const PhysicsTouch3D& left, const PhysicsTouch3D& right) { return left.key < right.key; });
        }

        /// Moves the pairs that the listener kept places of to where the step last saw them. Not sorted: those of one pair came in the order of the
        /// collision steps, so the last one stays
        void ReadPlaces(PhysicsWorld3DState& state) {
            const float units = state.built.unitsPerMeter;
            for (const PhysicsRawContact3D& noted : state.places) {
                const auto found = FindTouch(state.touching, noted.key);
                if (found != state.touching.end()) {
                    found->point = ToVec3(noted.point) * units;
                    found->normal = ToVec3(noted.normal);
                }
            }
        }

        /// Takes the touches whose key @p over holds for out of the list, to be ended by the next read
        template <typename TOver>
        void KeepPairs(PhysicsWorld3DState& state, const TOver& over) {
            size_t kept = 0;
            for (size_t i = 0; i < state.touching.size(); ++i) {
                PhysicsTouch3D& touch = state.touching[i];
                if (over(touch.key)) {
                    state.pendingEnds.push_back(eastl::move(touch));
                } else {
                    if (kept != i) {
                        state.touching[kept] = eastl::move(touch);
                    }
                    ++kept;
                }
            }
            state.touching.erase(state.touching.begin() + kept, state.touching.end());
        }

    }  // namespace

    bool FindPhysicsContactSide3D(const PhysicsWorld3DState& state, const JPH::BodyID& bodyId, const JPH::SubShapeID& sub, PhysicsContactSide& side) {
        const JPH::Body* const body = state.world.GetSystem().GetBodyLockInterfaceNoLock().TryGetBody(bodyId);
        if (body == nullptr) {
            return false;
        }
        const ColliderTag3D* const tag = FindColliderTag3D(*body, sub);
        SceneNode* const bodyNode = GetBodyNode3D(*body);
        if (tag == nullptr || tag->collider == nullptr || bodyNode == nullptr) {
            return false;
        }
        side = {IntrusivePtr<ColliderComponent>(tag->collider), IntrusivePtr<SceneNode>(&tag->collider->GetNode()), IntrusivePtr<SceneNode>(bodyNode), false};
        return true;
    }

    void ReadPhysicsContacts3D(PhysicsWorld3DState& state) {
        for (Vector<PhysicsContact>& contacts : state.contacts) {
            contacts.clear();
        }
        for (const PhysicsTouch3D& touch : state.pendingEnds) {
            Add(state, PhysicsContactKind::EndTouch, touch.a, touch.b);
        }
        state.pendingEnds.clear();

        state.listener.Take(state.noted, state.places);
        // One order whatever thread said what first, so the arrays are the same with any number of workers. Records of one key and kind come from the
        // collision steps, which Jolt runs one after another, so their arrival is their order; a stable sort would allocate
        for (size_t i = 0; i < state.noted.size(); ++i) {
            state.noted[i].order = static_cast<uint32_t>(i);
        }
        eastl::sort(state.noted.begin(), state.noted.end(), [](const PhysicsRawContact3D& left, const PhysicsRawContact3D& right) {
            if (left.key != right.key) {
                return left.key < right.key;
            }
            return left.kind != right.kind ? left.kind < right.kind : left.order < right.order;
        });
        ReadEnds(state);
        ReadBegins(state);
        ReadPlaces(state);
        state.noted.clear();
        state.places.clear();
    }

    void KeepPhysicsPairsOf(PhysicsWorld3DState& state, const JPH::BodyID& body) {
        const uint32_t id = body.GetIndexAndSequenceNumber();
        KeepPairs(state, [id](const PhysicsPairKey3D& key) { return key.body1 == id || key.body2 == id; });
    }

    void WakePhysicsPartners(PhysicsWorld3DState& state, const JPH::BodyID& body) {
        const uint32_t id = body.GetIndexAndSequenceNumber();
        JPH::BodyInterface& bodies = state.world.GetSystem().GetBodyInterface();
        for (const PhysicsTouch3D& touch : state.touching) {
            if (touch.key.body1 == id || touch.key.body2 == id) {
                bodies.ActivateBody(JPH::BodyID(touch.key.body1 == id ? touch.key.body2 : touch.key.body1));
            }
        }
    }

    void KeepExcludedPhysicsPairs(PhysicsWorld3DState& state) {
        KeepPairs(state, [&state](const PhysicsPairKey3D& key) { return state.jointFilter.Excludes(key.body1, key.body2); });
    }

    void ClearPhysicsContacts3D(PhysicsWorld3DState& state) {
        for (Vector<PhysicsContact>& contacts : state.contacts) {
            contacts.clear();
        }
        state.touching.clear();
        state.pendingEnds.clear();
        state.noted.clear();
        state.places.clear();
        state.begun.clear();
        state.listener.Clear();
    }

}  // namespace BECore
