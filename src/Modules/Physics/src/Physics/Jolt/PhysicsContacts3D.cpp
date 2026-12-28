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

        /// Jolt looks for pairs from awake bodies only, so it says it lost one that has none (`ContactListener::OnContactRemoved`), though the shapes still
        /// touch. With one awake the loss is real: a contact wakes no kinematic body, which may sleep on while a dynamic one comes and goes
        bool IsKeptBySleep(const JPH::Body* first, const JPH::Body* second) {
            return first != nullptr && second != nullptr && !first->IsActive() && !second->IsActive();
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

        /// True for two touches of one pair of colliders, either way round
        bool HaveSameColliders(const PhysicsTouch3D& first, const PhysicsTouch3D& second) {
            const ColliderComponent* const a = first.a.collider.Get();
            const ColliderComponent* const b = first.b.collider.Get();
            return (second.a.collider.Get() == a && second.b.collider.Get() == b) || (second.a.collider.Get() == b && second.b.collider.Get() == a);
        }

        /// Whether @p list, sorted by key, has a touch of the two colliders of @p touch that @p accept holds for. The touches of one first body stand
        /// together, and both bodies are looked at, since a write of a body type can turn a pair round
        template <typename TAccept>
        bool HasSibling(const Vector<PhysicsTouch3D>& list, const PhysicsTouch3D& touch, const TAccept& accept) {
            for (const uint32_t first : {touch.key.body1, touch.key.body2}) {
                auto other = eastl::lower_bound(list.begin(), list.end(), first, [](const PhysicsTouch3D& listed, uint32_t body) { return listed.key.body1 < body; });
                for (; other != list.end() && other->key.body1 == first; ++other) {
                    if (HaveSameColliders(*other, touch) && accept(*other)) {
                        return true;
                    }
                }
            }
            return false;
        }

        /**
         * @brief Marks every touch of a collider of several parts between the two bodies of @p key, which Jolt says are not in contact at all
         *
         * Jolt may report the parts that touch under other sub shapes after a sleep than before it, without a word about the old ones, which would
         * keep the pair of colliders in touch for ever.
         */
        void EndAllPartsOf(PhysicsWorld3DState& state, const PhysicsPairKey3D& key) {
            auto touch = eastl::lower_bound(state.touching.begin(), state.touching.end(), key.body1, [](const PhysicsTouch3D& listed, uint32_t body) { return listed.key.body1 < body; });
            for (; touch != state.touching.end() && touch->key.body1 == key.body1; ++touch) {
                if (touch->perCollider && touch->key.body2 == key.body2) {
                    touch->ended = true;
                }
            }
        }

        /// Marks the pairs Jolt says it lost and those begun and lost within the step before: a pair that is not in the world's touching list is one that
        /// ended already
        void ReadEnds(PhysicsWorld3DState& state) {
            for (PhysicsTouch3D& touch : state.touching) {
                if (!touch.lost) {
                    continue;
                }
                touch.ended = true;
                // Its loss named no listed touch when it came, so the stale touches of the pair are looked for here. A pair that sleeps by now has no
                // contact for Jolt to tell of, though the shapes may touch
                if (touch.perCollider && !IsKeptBySleep(FindBody(state, touch.key.body1), FindBody(state, touch.key.body2)) &&
                    !state.world.GetSystem().WereBodiesInContact(JPH::BodyID(touch.key.body1), JPH::BodyID(touch.key.body2))) {
                    EndAllPartsOf(state, touch.key);
                }
            }
            for (const PhysicsRawContact3D& noted : state.noted) {
                if (noted.kind != PhysicsRawContactKind::Removed) {
                    continue;
                }
                const auto found = FindPhysicsTouch3D(state.touching, noted.key);
                if (found == state.touching.end() || found->ended) {
                    continue;
                }
                if (IsKeptBySleep(FindBody(state, noted.key.body1), FindBody(state, noted.key.body2))) {
                    continue;
                }
                found->ended = true;
                if (found->perCollider && !state.world.GetSystem().WereBodiesInContact(JPH::BodyID(noted.key.body1), JPH::BodyID(noted.key.body2))) {
                    EndAllPartsOf(state, noted.key);
                }
            }
        }

        /// Ends what ReadEnds() and ReadBegins() marked and no sighting took back: each shape pair by itself, a pair of colliders of several parts once,
        /// when none of its touches is left
        void EndMarked(PhysicsWorld3DState& state) {
            bool ended = false;
            for (const PhysicsTouch3D& touch : state.touching) {
                if (!touch.ended) {
                    continue;
                }
                ended = true;
                // The first by key speaks for the ended ones of a pair
                if (!touch.perCollider || !HasSibling(state.touching, touch, [&](const PhysicsTouch3D& other) { return !other.ended || other.key < touch.key; })) {
                    Add(state, PhysicsContactKind::EndTouch, touch.a, touch.b);
                }
            }
            if (ended) {
                state.touching.erase(eastl::remove_if(state.touching.begin(), state.touching.end(), [](const PhysicsTouch3D& touch) { return touch.ended; }), state.touching.end());
            }
        }

        /// A hit of the two colliders of @p touch: for one of several parts, the hit that another of its shapes made this step takes the faster speed
        void AddHit(PhysicsWorld3DState& state, const PhysicsTouch3D& touch, const Vec3& point, const Vec3& normal, float approachSpeed) {
            if (touch.perCollider) {
                for (PhysicsContact& hit : state.contacts[static_cast<size_t>(PhysicsContactKind::Hit)]) {
                    const bool same = (hit.a.collider == touch.a.collider && hit.b.collider == touch.b.collider) || (hit.a.collider == touch.b.collider && hit.b.collider == touch.a.collider);
                    if (same) {
                        hit.approachSpeed = eastl::max(hit.approachSpeed, approachSpeed);
                        return;
                    }
                }
            }
            Add(state, PhysicsContactKind::Hit, touch.a, touch.b, point, normal, approachSpeed);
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
                uint32_t seenLast = 0;  // the latest arrivals of the key's sightings and losses; the 0 of none is later than nothing
                uint32_t removedLast = 0;
                for (; first < count && state.noted[first].key == noted.key; ++first) {
                    const PhysicsRawContact3D& record = state.noted[first];
                    approach = eastl::max(approach, record.approachSpeed);
                    uint32_t& latest = record.kind == PhysicsRawContactKind::Removed ? removedLast : seenLast;
                    latest = eastl::max(latest, record.order);
                }
                // The sort puts Removed last, so a key whose first record is one has nothing else
                if (noted.kind == PhysicsRawContactKind::Removed) {
                    continue;
                }
                const bool lostLast = removedLast > seenLast;
                const auto found = FindPhysicsTouch3D(state.touching, noted.key);
                const bool listed = found != state.touching.end();
                if (listed && lostLast) {
                    // Sleep comes only after the last collision step, so no sleep explains a loss that follows a sighting of this step
                    found->ended = true;
                } else if (listed && found->perCollider) {
                    // A shape of several parts that Jolt lost and found again within the step never ended
                    found->ended = false;
                    found->lost = false;
                }
                // A touch of an earlier step that was begun and lost is over: one that came and went again since is another one
                const bool begins = !listed || (found->ended && (!lostLast || found->lost));
                PhysicsTouch3D fresh;
                if (begins) {
                    fresh.key = noted.key;
                    const ColliderTag3D* const first = FindPhysicsContactSide3D(state, noted.body1, noted.sub1, fresh.a);
                    const ColliderTag3D* const second = FindPhysicsContactSide3D(state, noted.body2, noted.sub2, fresh.b);
                    if (first == nullptr || second == nullptr) {
                        continue;
                    }
                    fresh.perCollider = first->perCollider || second->perCollider;
                }
                const PhysicsTouch3D& touch = begins ? fresh : *found;
                const Vec3 point = ToVec3(noted.point) * units;
                const Vec3 normal = ToVec3(noted.normal);
                if (begins) {
                    fresh.point = point;
                    fresh.normal = normal;
                    fresh.lost = lostLast;
                    // In touch already, or begun just now, by another of the shapes
                    const auto any = [](const PhysicsTouch3D&) { return true; };
                    if (!fresh.perCollider || (!HasSibling(state.touching, fresh, any) && !HasSibling(state.begun, fresh, any))) {
                        Add(state, PhysicsContactKind::BeginTouch, touch.a, touch.b, point, normal);
                    }
                }
                // A pair at rest is pressed together by gravity alone, so a threshold of 0 would call every touch a hit
                if (approach > 0.0f && approach >= hitSpeed) {
                    AddHit(state, touch, point, normal, approach * units);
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
                const auto found = FindPhysicsTouch3D(state.touching, noted.key);
                if (found != state.touching.end()) {
                    found->point = ToVec3(noted.point) * units;
                    found->normal = ToVec3(noted.normal);
                }
            }
        }

        /// Takes the touches whose key @p over holds for out of the list, to be ended by the next read
        template <typename TOver>
        void KeepPairs(PhysicsWorld3DState& state, const TOver& over) {
            // Several touches of one pair of colliders end as one. @p over takes the shapes of bodies, so it takes all of them or none, and the first
            // by key speaks for them; the others are dropped without an end
            for (PhysicsTouch3D& touch : state.touching) {
                touch.ended = touch.perCollider && over(touch.key) && HasSibling(state.touching, touch, [&](const PhysicsTouch3D& other) { return other.key < touch.key; });
            }
            size_t kept = 0;
            for (size_t i = 0; i < state.touching.size(); ++i) {
                PhysicsTouch3D& touch = state.touching[i];
                if (over(touch.key)) {
                    if (!touch.ended) {
                        state.pendingEnds.push_back(eastl::move(touch));
                    }
                } else {
                    if (kept != i) {
                        state.touching[kept] = eastl::move(touch);
                    }
                    ++kept;
                }
            }
            state.touching.erase(state.touching.begin() + kept, state.touching.end());
        }

        auto FindTakenBody(const Vector<PhysicsTakenBody3D>& taken, uint32_t id) {
            return eastl::lower_bound(taken.begin(), taken.end(), id, [](const PhysicsTakenBody3D& listed, uint32_t wanted) { return listed.id < wanted; });
        }

        /// The call of KeepPhysicsPairsOf() that takes the pair of @p key: that for the first of its bodies to be named, UINT32_MAX for none
        uint32_t TakingCall(const Vector<PhysicsTakenBody3D>& taken, const PhysicsPairKey3D& key) {
            uint32_t call = UINT32_MAX;
            for (const uint32_t body : {key.body1, key.body2}) {
                const auto found = FindTakenBody(taken, body);
                if (found != taken.end() && found->id == body) {
                    call = eastl::min(call, found->order);
                }
            }
            return call;
        }

    }  // namespace

    const ColliderTag3D* FindPhysicsContactSide3D(const PhysicsWorld3DState& state, const JPH::BodyID& bodyId, const JPH::SubShapeID& sub, PhysicsContactSide& side) {
        const JPH::Body* const body = state.world.GetSystem().GetBodyLockInterfaceNoLock().TryGetBody(bodyId);
        if (body == nullptr) {
            return nullptr;
        }
        const ColliderTag3D* const tag = FindColliderTag3D(*body, sub);
        SceneNode* const bodyNode = GetBodyNode3D(*body);
        if (tag == nullptr || tag->collider == nullptr || bodyNode == nullptr) {
            return nullptr;
        }
        side = {IntrusivePtr<ColliderComponent>(tag->collider), IntrusivePtr<SceneNode>(&tag->collider->GetNode()), IntrusivePtr<SceneNode>(bodyNode), false};
        return tag;
    }

    void ReadPhysicsContacts3D(PhysicsWorld3DState& state) {
        FlushPhysicsPairs3D(state);
        for (Vector<PhysicsContact>& contacts : state.contacts) {
            contacts.clear();
        }
        for (const PhysicsTouch3D& touch : state.pendingEnds) {
            Add(state, PhysicsContactKind::EndTouch, touch.a, touch.b);
        }
        state.pendingEnds.clear();

        state.listener.Take(state.noted, state.places);
        // One order whatever thread said what first, so the arrays are the same with any number of workers. Records of one key come from the collision
        // steps, which Jolt runs one after another, so their arrival is their order, between the kinds too (ReadBegins); a stable sort would allocate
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
        EndMarked(state);
        ReadPlaces(state);
        state.noted.clear();
        state.places.clear();
    }

    void KeepPhysicsPairsOf(PhysicsWorld3DState& state, const JPH::BodyID& body) {
        const uint32_t id = body.GetIndexAndSequenceNumber();
        Vector<PhysicsTakenBody3D>& taken = state.takenBodies;
        const auto place = FindTakenBody(taken, id);
        // One named before keeps its turn: its pairs went with that call
        if (place == taken.end() || place->id != id) {
            taken.insert(place, PhysicsTakenBody3D{id, static_cast<uint32_t>(taken.size())});
        }
    }

    void FlushPhysicsPairs3D(PhysicsWorld3DState& state) {
        const Vector<PhysicsTakenBody3D>& taken = state.takenBodies;
        if (taken.empty()) {
            return;
        }
        const size_t first = state.pendingEnds.size();
        KeepPairs(state, [&taken](const PhysicsPairKey3D& key) { return TakingCall(taken, key) != UINT32_MAX; });
        eastl::sort(state.pendingEnds.begin() + first, state.pendingEnds.end(), [&taken](const PhysicsTouch3D& left, const PhysicsTouch3D& right) {
            const uint32_t leftCall = TakingCall(taken, left.key);
            const uint32_t rightCall = TakingCall(taken, right.key);
            return leftCall != rightCall ? leftCall < rightCall : left.key < right.key;
        });
        state.takenBodies.clear();
    }

    void WakePhysicsPartners(PhysicsWorld3DState& state, const JPH::BodyID& body) {
        const uint32_t id = body.GetIndexAndSequenceNumber();
        WakePhysicsPartners(state, Span<const uint32_t>(&id, 1));
    }

    void WakePhysicsPartners(PhysicsWorld3DState& state, Span<const uint32_t> sortedBodies) {
        if (sortedBodies.empty()) {
            return;
        }
        FlushPhysicsPairs3D(state);
        JPH::BodyInterface& bodies = state.world.GetSystem().GetBodyInterface();
        const auto among = [sortedBodies](uint32_t id) { return eastl::binary_search(sortedBodies.begin(), sortedBodies.end(), id); };
        for (const PhysicsTouch3D& touch : state.touching) {
            if (among(touch.key.body1)) {
                bodies.ActivateBody(JPH::BodyID(touch.key.body2));
            }
            if (among(touch.key.body2)) {
                bodies.ActivateBody(JPH::BodyID(touch.key.body1));
            }
        }
    }

    void KeepExcludedPhysicsPairs(PhysicsWorld3DState& state) {
        // The ends of what was taken out before come first
        FlushPhysicsPairs3D(state);
        KeepPairs(state, [&state](const PhysicsPairKey3D& key) { return state.jointFilter.Excludes(key.body1, key.body2); });
    }

    void ClearPhysicsContacts3D(PhysicsWorld3DState& state) {
        for (Vector<PhysicsContact>& contacts : state.contacts) {
            contacts.clear();
        }
        state.touching.clear();
        state.pendingEnds.clear();
        state.takenBodies.clear();
        state.noted.clear();
        state.places.clear();
        state.begun.clear();
        state.listener.Clear();
    }

}  // namespace BECore
