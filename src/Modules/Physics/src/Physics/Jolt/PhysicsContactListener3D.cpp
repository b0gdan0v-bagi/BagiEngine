#include "PhysicsContactListener3D.h"

// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Collision/CollideShape.h>
// clang-format on
#include <Physics/Jolt/ColliderTag3D.h>

namespace BECore {

    namespace {

        /// The tag of the leaf shape of @p body that @p id names; null for a shape that carries none
        const ColliderTag3D* FindTag(const JPH::Body& body, const JPH::SubShapeID& id) {
            return reinterpret_cast<const ColliderTag3D*>(static_cast<uintptr_t>(body.GetShape()->GetSubShapeUserData(id)));
        }

    }  // namespace

    JPH::ValidateResult PhysicsContactListener3D::OnContactValidate(const JPH::Body& body1, const JPH::Body& body2, JPH::RVec3Arg /*baseOffset*/, const JPH::CollideShapeResult& result) {
        if (!_layersUsed) {
            return JPH::ValidateResult::AcceptAllContactsForThisBodyPair;
        }
        const ColliderTag3D* const first = FindTag(body1, result.mSubShapeID1);
        const ColliderTag3D* const second = FindTag(body2, result.mSubShapeID2);
        if (first == nullptr || second == nullptr) {
            return JPH::ValidateResult::AcceptContact;
        }
        // Each must be in the other's mask, as in 2D; one shape of a body may be blocked by what another of the same body is not
        const bool meet = (first->category & second->mask) != 0 && (second->category & first->mask) != 0;
        return meet ? JPH::ValidateResult::AcceptContact : JPH::ValidateResult::RejectContact;
    }

}  // namespace BECore
