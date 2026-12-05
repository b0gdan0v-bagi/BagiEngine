#pragma once

#include <BECore/Animation/Easing.h>
#include <BECore/Board/ItemPlacement.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /// How an item of a board gets from a slot of one zone to a slot of another (ItemBoardComponent, the field `moves`)
    struct ItemMoveRule {
        BE_CLASS(ItemMoveRule)

        BE_REFLECT_FIELD PoolString from;                      ///< the name of the zone the item leaves; empty: any
        BE_REFLECT_FIELD PoolString to;                        ///< of the zone it goes to, the same one for a move within a zone; empty: any
        BE_REFLECT_FIELD float duration = 0.0f;                ///< seconds; zero or less: the item is on its slot at once
        BE_REFLECT_FIELD EaseType ease = EaseType::QuadInOut;  ///< of the way, the turn and the scale
        BE_REFLECT_FIELD float arc = 0.0f;                     ///< how high the path goes at half time, up the board (-y) and in z
    };

    /// Reported by a board when a move of an item ends on its slot
    struct ItemArrival {
        BE_EVENT(ItemArrival)

        BE_REFLECT_FIELD uint32_t key = 0;
        BE_REFLECT_FIELD PoolString zone;
        BE_REFLECT_FIELD int32_t index = 0;
    };

    /// One move of an item that is under way; the slot it is bound for is not part of it, so that the slot may change under it
    struct ItemMove {
        ItemPlacement start;
        float elapsed = 0.0f;  ///< seconds of the rule's duration
        float duration = 0.0f;
        float arc = 0.0f;
        EaseType ease = EaseType::Linear;
        uint32_t batch = 0;  ///< names the view that began it

        /// Where the item stands now on its way to @p target; exactly @p target once the duration has passed
        [[nodiscard]] ItemPlacement PlaceTowards(const ItemPlacement& target) const;
    };

    /// The move the first rule that matches the two zones gives from @p start; empty when no rule matches or the one that does gives no time
    [[nodiscard]] Optional<ItemMove> PlanItemMove(Span<const ItemMoveRule> rules, PoolString from, PoolString to, const ItemPlacement& start);

}  // namespace BECore
