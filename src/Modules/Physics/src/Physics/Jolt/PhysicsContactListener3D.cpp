#include "PhysicsContactListener3D.h"

// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/ContactListener.h>
// clang-format on
#include <EASTL/algorithm.h>
#include <Physics/Jolt/ColliderTag3D.h>

namespace BECore {

    namespace {

        PhysicsPairKey3D MakeKey(const JPH::BodyID& body1, const JPH::SubShapeID& sub1, const JPH::BodyID& body2, const JPH::SubShapeID& sub2) {
            return {body1.GetIndexAndSequenceNumber(), sub1.GetValue(), body2.GetIndexAndSequenceNumber(), sub2.GetValue()};
        }

    }  // namespace

    void PhysicsContactListener3D::Take(Vector<PhysicsRawContact3D>& noted, Vector<PhysicsRawContact3D>& places) {
        noted.clear();
        places.clear();
        LockGuard lock(_mutex);
        noted.swap(_noted);
        places.swap(_places);
    }

    void PhysicsContactListener3D::Clear() {
        LockGuard lock(_mutex);
        _noted.clear();
        _places.clear();
    }

    JPH::ValidateResult PhysicsContactListener3D::OnContactValidate(const JPH::Body& body1, const JPH::Body& body2, JPH::RVec3Arg /*baseOffset*/, const JPH::CollideShapeResult& result) {
        if (!_layersUsed) {
            return JPH::ValidateResult::AcceptAllContactsForThisBodyPair;
        }
        const ColliderTag3D* const first = FindColliderTag3D(body1, result.mSubShapeID1);
        const ColliderTag3D* const second = FindColliderTag3D(body2, result.mSubShapeID2);
        if (first == nullptr || second == nullptr) {
            return JPH::ValidateResult::AcceptContact;
        }
        // Each must be in the other's mask, as in 2D; one shape of a body may be blocked by what another of the same body is not
        const bool meet = (first->category & second->mask) != 0 && (second->category & first->mask) != 0;
        return meet ? JPH::ValidateResult::AcceptContact : JPH::ValidateResult::RejectContact;
    }

    void PhysicsContactListener3D::OnContactAdded(const JPH::Body& body1, const JPH::Body& body2, const JPH::ContactManifold& manifold, JPH::ContactSettings& /*settings*/) {
        Note(PhysicsRawContactKind::Added, body1, body2, manifold);
    }

    void PhysicsContactListener3D::OnContactPersisted(const JPH::Body& body1, const JPH::Body& body2, const JPH::ContactManifold& manifold, JPH::ContactSettings& /*settings*/) {
        Note(PhysicsRawContactKind::Persisted, body1, body2, manifold);
    }

    void PhysicsContactListener3D::OnContactRemoved(const JPH::SubShapeIDPair& pair) {
        // Nothing of the bodies is read: they may be gone, or being moved by another thread
        PhysicsRawContact3D noted;
        noted.kind = PhysicsRawContactKind::Removed;
        noted.key = MakeKey(pair.GetBody1ID(), pair.GetSubShapeID1(), pair.GetBody2ID(), pair.GetSubShapeID2());
        LockGuard lock(_mutex);
        _noted.push_back(noted);
    }

    void PhysicsContactListener3D::Note(PhysicsRawContactKind kind, const JPH::Body& body1, const JPH::Body& body2, const JPH::ContactManifold& manifold) {
        const size_t count = manifold.mRelativeContactPointsOn1.size();
        if (count == 0) {
            return;
        }
        JPH::Vec3 sum = JPH::Vec3::sZero();
        for (const JPH::Vec3& relative : manifold.mRelativeContactPointsOn1) {
            sum += relative;
        }
        PhysicsRawContact3D noted;
        noted.kind = kind;
        noted.body1 = body1.GetID();
        noted.body2 = body2.GetID();
        noted.sub1 = manifold.mSubShapeID1;
        noted.sub2 = manifold.mSubShapeID2;
        noted.key = MakeKey(noted.body1, noted.sub1, noted.body2, noted.sub2);
        noted.normal = manifold.mWorldSpaceNormal;
        noted.point = JPH::Vec3(manifold.mBaseOffset) + sum / static_cast<float>(count);
        // The velocities are those of before the contact is solved; body 2 lies on the side the normal points to
        noted.approachSpeed = (body1.GetPointVelocity(noted.point) - body2.GetPointVelocity(noted.point)).Dot(noted.normal);
        // A pair that touches already and does not hit is no news, which keeps a pile at rest from filling the buffer
        const bool touching = IsTouching(noted.key);
        const bool news = kind != PhysicsRawContactKind::Persisted || !touching || (noted.approachSpeed > 0.0f && noted.approachSpeed >= _hitSpeed);
        // Apart from the news, so that the contact arrays are made of the same records whether places are kept or not
        const bool place = _keepPlaces && touching;
        if (!news && !place) {
            return;
        }
        LockGuard lock(_mutex);
        if (news) {
            _noted.push_back(noted);
        }
        if (place) {
            _places.push_back(noted);
        }
    }

    bool PhysicsContactListener3D::IsTouching(const PhysicsPairKey3D& key) const {
        const Vector<PhysicsTouch3D>& touching = *_touching;
        const auto found = eastl::lower_bound(touching.begin(), touching.end(), key, [](const PhysicsTouch3D& touch, const PhysicsPairKey3D& wanted) { return touch.key < wanted; });
        return found != touching.end() && found->key == key;
    }

}  // namespace BECore
