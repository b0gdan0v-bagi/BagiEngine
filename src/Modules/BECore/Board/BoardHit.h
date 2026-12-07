#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/Math/Vec3.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <cstdint>
#include <limits>

namespace BECore {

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

    /// A board that says what is under a ray, whatever its geometry is made of
    class IBoardHitTest {
    public:
        virtual ~IBoardHitTest() = default;

        /**
         * @brief The topmost answer under @p ray that @p accept takes, empty without one: the items first, then the slots, then the areas of the zones
         *
         * Among the items the one drawn on top comes first; among slots and among areas the one of the later zone in tree order, and in one zone the
         * slot drawn on top. An answer that is refused lets the next one through, so what takes no gesture shields nothing. @p accept only looks:
         * it changes neither the board nor its tree and tests no ray.
         *
         * @p sizeAs: the key of the item whose size a slot takes in a zone that says no slot size and holds no item, as when that item is dragged
         * there; zero: such a zone has its area only
         */
        [[nodiscard]] virtual Optional<BoardHit> HitTest(const BoardRay& ray, uint32_t sizeAs, FunctionRef<bool(const BoardHit&)> accept) = 0;
    };

}  // namespace BECore
