#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/Math/Vec3.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <limits>

namespace BECore {

    class ItemBoardComponent;

    /// A ray in scene space: what a board is asked about. The direction need not be of unit length
    struct BoardRay {
        Vec3 origin;
        Vec3 direction;

        /// The ray of a 2D pointer at @p point of the scene: down -z from above every height a board has
        [[nodiscard]] static BoardRay ThroughScenePoint(Vec2 point) {
            return {.origin = {point.x, point.y, std::numeric_limits<float>::max()}, .direction = {0.0f, 0.0f, -1.0f}};
        }
    };

    /// What of a board is under a ray: an item, a slot, or the area of a zone outside every slot
    struct BoardHit {
        uint32_t key = 0;    ///< of the item, or of the one resting on the slot; zero: none
        PoolString zone;     ///< the name of its node
        int32_t index = -1;  ///< of the slot; -1: the area of the zone

        [[nodiscard]] bool operator==(const BoardHit&) const = default;
    };

    using IBoardHitTest [[deprecated("use ItemBoardComponent")]] = ItemBoardComponent;

}  // namespace BECore
