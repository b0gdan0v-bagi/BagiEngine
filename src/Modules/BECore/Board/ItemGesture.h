#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore {

    /// What a pointer does to a board
    CORE_ENUM(ItemGestureKind, uint8_t, Tap, Drag, Hover)

    /// Which gesture a board takes where, and what that does (ItemGesturesComponent, the field `rules`)
    struct ItemGestureRule {
        BE_CLASS(ItemGestureRule)

        BE_REFLECT_FIELD ItemGestureKind gesture = ItemGestureKind::Tap;
        BE_REFLECT_FIELD PoolString from;        ///< the name of the zone it starts in; empty: any
        BE_REFLECT_FIELD Vector<PoolString> to;  ///< the names of the zones a drag may end in; empty: any
        BE_REFLECT_FIELD PoolString action;      ///< of a tap or a drag; empty: only the event says it happened
        BE_REFLECT_FIELD PoolString state;       ///< the mark a hover puts on the item under the pointer
    };

    /// What an event of ItemGesturesComponent says. The numbers of keys are the game's and mean nothing to the engine
    struct ItemGesture {
        BE_EVENT(ItemGesture)

        BE_REFLECT_FIELD PoolString action;  ///< of the rule
        BE_REFLECT_FIELD uint32_t key = 0;   ///< of the item; zero: a tap on a slot or an area that holds none
        BE_REFLECT_FIELD PoolString zone;    ///< where it started
        BE_REFLECT_FIELD int32_t index = -1;
        BE_REFLECT_FIELD uint32_t targetKey = 0;  ///< of the item a drag ended on, as are the next two of a drop; none of any other event
        BE_REFLECT_FIELD PoolString targetZone;
        BE_REFLECT_FIELD int32_t targetIndex = -1;  ///< -1: the area of the target zone
    };

}  // namespace BECore
