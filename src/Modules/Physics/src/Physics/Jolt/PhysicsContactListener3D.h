#pragma once

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/BodyID.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/Shape/SubShapeID.h>
// clang-format on
#include <BECore/Types/Types.h>
#include <EASTL/algorithm.h>
#include <Physics/PhysicsContacts.h>
#include <cstdint>

namespace BECore {

    /// The two shapes of a contact, by what Jolt names them with: the bodies (index and sequence number, so a reused index is another body) and the sub shapes
    struct PhysicsPairKey3D {
        uint32_t body1 = 0;
        uint32_t sub1 = 0;
        uint32_t body2 = 0;
        uint32_t sub2 = 0;

        bool operator==(const PhysicsPairKey3D&) const = default;

        bool operator<(const PhysicsPairKey3D& other) const {
            if (body1 != other.body1) {
                return body1 < other.body1;
            }
            if (sub1 != other.sub1) {
                return sub1 < other.sub1;
            }
            if (body2 != other.body2) {
                return body2 < other.body2;
            }
            return sub2 < other.sub2;
        }
    };

    /// A pair of shapes that began to touch: the sides are kept as they were then, so the end names them though a collider or a body has gone since
    struct PhysicsTouch3D {
        PhysicsPairKey3D key;
        PhysicsContactSide a;
        PhysicsContactSide b;
        Vec3 point;   // in scene units: where the touch began, or where a step last saw it while the listener kept places
        Vec3 normal;  // from a to b, of the same moment as the point
        // A side is a shape of several parts (ColliderTag3D::perCollider): the touches of the two colliders begin, hit and end as one
        bool perCollider = false;
        bool ended = false;  // scratch of PhysicsContacts3D
        bool lost = false;   // begun and lost within one world step: the next read ends it
    };

    /// The touch of @p key in @p touching, a list sorted by key; its end when there is none
    template <typename TTouches>
    [[nodiscard]] auto FindPhysicsTouch3D(TTouches& touching, const PhysicsPairKey3D& key) {
        const auto found = eastl::lower_bound(touching.begin(), touching.end(), key, [](const PhysicsTouch3D& touch, const PhysicsPairKey3D& wanted) { return touch.key < wanted; });
        return found != touching.end() && found->key == key ? found : touching.end();
    }

    CORE_ENUM(PhysicsRawContactKind, uint8_t, Added, Persisted, Removed)

    /// What the listener saw of a contact on a worker thread: no component is read before the step is over
    struct PhysicsRawContact3D {
        PhysicsRawContactKind kind = PhysicsRawContactKind::Added;
        PhysicsPairKey3D key;
        JPH::BodyID body1;
        JPH::BodyID body2;
        JPH::SubShapeID sub1;  // Added and Persisted only, as the two below
        JPH::SubShapeID sub2;
        JPH::Vec3 point = JPH::Vec3::sZero();   // in metres: the mean of the manifold's points on body 1
        JPH::Vec3 normal = JPH::Vec3::sZero();  // from body 1 to body 2
        float approachSpeed = 0.0f;             // in metres per second, along the normal, before the contact was solved
        uint32_t order = 0;                     // its place in the order of arrival, set by the read for its sort
    };

    /**
     * @brief The contact listener of a 3D world (`Physics/Jolt/CLAUDE.md`, "3D world")
     *
     * Jolt calls it from several threads at once, so it reads and appends nothing of the scene: the layers and masks of the colliders are checked here,
     * per shape, on what the shapes carry (ColliderTag3D), and a touch is only noted as a PhysicsRawContact3D for the main thread to read after the step
     * (ReadPhysicsContacts3D).
     */
    class PhysicsContactListener3D final : public JPH::ContactListener {
    public:
        /// Whether any collider has a layer or a mask; set between steps, never during one. Without any, every contact is accepted at once
        void SetLayersUsed(bool used) {
            _layersUsed = used;
        }

        /// The pairs that touch now, sorted by key, which a step must not change while it runs: a pair of it that persists is no news unless it hits
        void SetTouching(const Vector<PhysicsTouch3D>& touching) {
            _touching = &touching;
        }

        /// The approach speed in metres per second from which a pair that already touches is noted again, for a hit; set between steps
        void SetHitSpeed(float speed) {
            _hitSpeed = speed;
        }

        /// Whether where a pair that touches already is now is kept too, for the debug draw; set between steps. What is noted is the same either way
        void SetKeepPlaces(bool keep) {
            _keepPlaces = keep;
        }

        /// Moves what the last step noted to @p noted and the places it kept to @p places, in the order they came; clears both first
        void Take(Vector<PhysicsRawContact3D>& noted, Vector<PhysicsRawContact3D>& places);

        /// Forgets what was noted
        void Clear();

        JPH::ValidateResult OnContactValidate(const JPH::Body& body1, const JPH::Body& body2, JPH::RVec3Arg baseOffset, const JPH::CollideShapeResult& result) override;
        void OnContactAdded(const JPH::Body& body1, const JPH::Body& body2, const JPH::ContactManifold& manifold, JPH::ContactSettings& settings) override;
        void OnContactPersisted(const JPH::Body& body1, const JPH::Body& body2, const JPH::ContactManifold& manifold, JPH::ContactSettings& settings) override;
        void OnContactRemoved(const JPH::SubShapeIDPair& pair) override;

    private:
        void Note(PhysicsRawContactKind kind, const JPH::Body& body1, const JPH::Body& body2, const JPH::ContactManifold& manifold);

        Mutex _mutex{BE_LOCK_SITE("Physics contacts 3D")};
        Vector<PhysicsRawContact3D> _noted;   // under _mutex
        Vector<PhysicsRawContact3D> _places;  // under _mutex
        const Vector<PhysicsTouch3D>* _touching = nullptr;
        float _hitSpeed = 0.0f;
        bool _layersUsed = false;
        bool _keepPlaces = false;
    };

}  // namespace BECore
