#pragma once

#include <BECore/Math/Quat.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /**
     * @brief Where a zone puts one item: the centre, the turn and the scale, never a rectangle, which a turned or a three-dimensional item has none of
     *
     * In the box space of the zone's node ((0, 0) at the top left corner of its box, +x right, +y down); +z is the height above the zone's plane.
     */
    struct ItemPlacement {
        Vec3 position;  ///< of the centre of the item's box
        Quat rotation;  ///< of the item about its centre; a positive turn about +Z is clockwise on the screen
        Vec3 scale{1.0f, 1.0f, 1.0f};
        Optional<int32_t> order;  ///< the place of the slot in the zone's draw order, a lower one under; empty: the index of the slot

        [[nodiscard]] bool operator==(const ItemPlacement&) const = default;
    };

}  // namespace BECore
