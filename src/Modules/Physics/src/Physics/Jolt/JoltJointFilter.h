#pragma once

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/BodyID.h>
#include <Jolt/Physics/Collision/CollisionGroup.h>
#include <Jolt/Physics/Collision/GroupFilter.h>
// clang-format on
#include <BECore/Types/Types.h>
#include <cstdint>

/**
 * @file JoltJointFilter.h
 * @brief Keeps the two bodies of a joint from colliding: the collision group of each jointed body, whose id is that of the body itself
 */

namespace BECore {

    /// Jolt's workers read it during an update, so it is changed only between steps
    class JoltJointFilter final : public JPH::GroupFilter {
    public:
        /// Lives in its owner, which outlives the bodies that hold it
        JoltJointFilter() {
            SetEmbedded();
        }

        /// What @p body is given to be asked about
        [[nodiscard]] JPH::CollisionGroup GroupOf(const JPH::BodyID& body) const {
            return JPH::CollisionGroup(this, body.GetIndexAndSequenceNumber(), 0);
        }

        /// Forgets every pair and keeps the room they took
        void Clear() {
            _excluded.clear();
        }

        /// The two are not to collide; Sort() before the next step
        void Exclude(const JPH::BodyID& first, const JPH::BodyID& second);
        void Sort();
        /// Of the two bodies of these ids (`BodyID::GetIndexAndSequenceNumber()`), after Sort()
        [[nodiscard]] bool Excludes(uint32_t first, uint32_t second) const;

        [[nodiscard]] bool CanCollide(const JPH::CollisionGroup& first, const JPH::CollisionGroup& second) const override;

    private:
        Vector<uint64_t> _excluded;  // a number per pair, the same whichever way round; sorted
    };

}  // namespace BECore
