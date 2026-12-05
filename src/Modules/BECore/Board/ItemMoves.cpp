#include "ItemMoves.h"

#include <EASTL/algorithm.h>
#include <Generated/ItemMoves.gen.hpp>
#include <cmath>

namespace BECore {

    namespace {

        /// Scales t (1 - t) so that the path is at the height of the arc at half time
        constexpr float kParabolaPeak = 4.0f;

    }  // namespace

    ItemPlacement ItemMove::PlaceTowards(const ItemPlacement& target) const {
        const float t = elapsed < duration ? eastl::clamp(elapsed / duration, 0.0f, 1.0f) : 1.0f;
        if (t >= 1.0f) {
            return target;
        }
        const float eased = Ease(ease, t);
        // By the time and not by the eased way, which may overshoot
        const float height = arc * kParabolaPeak * t * (1.0f - t);
        ItemPlacement placement = target;
        placement.position = Lerp(start.position, target.position, eased);
        placement.position.y -= height;
        placement.position.z += height;
        placement.rotation = Slerp(start.rotation, target.rotation, eased);
        placement.scale = Lerp(start.scale, target.scale, eased);
        return placement;
    }

    Optional<ItemMove> PlanItemMove(Span<const ItemMoveRule> rules, PoolString from, PoolString to, const ItemPlacement& start) {
        for (const ItemMoveRule& rule : rules) {
            if ((rule.from.Empty() || rule.from == from) && (rule.to.Empty() || rule.to == to)) {
                // A rule is a file's or a client's to write: a duration that never ends is none
                if (!(rule.duration > 0.0f) || !std::isfinite(rule.duration)) {
                    return std::nullopt;
                }
                return ItemMove{.start = start, .duration = rule.duration, .arc = std::isfinite(rule.arc) ? rule.arc : 0.0f, .ease = rule.ease};
            }
        }
        return std::nullopt;
    }

}  // namespace BECore
