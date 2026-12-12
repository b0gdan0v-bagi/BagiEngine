#include "JoltJointFilter.h"

#include <EASTL/algorithm.h>
#include <EASTL/sort.h>

namespace BECore {

    namespace {

        uint64_t PairOf(uint32_t first, uint32_t second) {
            return (static_cast<uint64_t>(eastl::min(first, second)) << 32) | eastl::max(first, second);
        }

    }  // namespace

    void JoltJointFilter::Exclude(const JPH::BodyID& first, const JPH::BodyID& second) {
        _excluded.push_back(PairOf(first.GetIndexAndSequenceNumber(), second.GetIndexAndSequenceNumber()));
    }

    void JoltJointFilter::Sort() {
        eastl::sort(_excluded.begin(), _excluded.end());
    }

    bool JoltJointFilter::Excludes(uint32_t first, uint32_t second) const {
        return eastl::binary_search(_excluded.begin(), _excluded.end(), PairOf(first, second));
    }

    bool JoltJointFilter::CanCollide(const JPH::CollisionGroup& first, const JPH::CollisionGroup& second) const {
        // A body with no joint has no group, whose id is that of no body
        return !Excludes(first.GetGroupID(), second.GetGroupID());
    }

}  // namespace BECore
