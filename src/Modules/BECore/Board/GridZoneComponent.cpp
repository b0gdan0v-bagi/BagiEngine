#include "GridZoneComponent.h"

#include <EASTL/algorithm.h>
#include <Generated/GridZoneComponent.gen.hpp>

namespace BECore {

    ItemPlacement GridZoneComponent::PlaceSlot(const ItemSlotQuery& query) const {
        const ItemSlotQuery slotQuery = Sanitized(query);
        const Vec2 slot = ResolveSlotSize(slotQuery.itemSize);
        const Vec2 gap = GetGap();
        const int32_t columns = eastl::max(_columns, 1);
        const int32_t declaredRows = eastl::max(_rows, 0);
        const int32_t usedRows = (slotQuery.count - 1) / columns + 1;
        const float pitchX = eastl::max(slot.x + gap.x, 0.0f);
        float pitchY = eastl::max(slot.y + gap.y, 0.0f);

        if (declaredRows > 0 && usedRows > declaredRows) {
            const float room = slotQuery.area.y > 0.0f ? slotQuery.area.y : slot.y + static_cast<float>(declaredRows - 1) * pitchY;
            const float steps = static_cast<float>(usedRows - 1);
            pitchY = eastl::min(pitchY, eastl::max((room - slot.y) / steps, 0.0f));
        }

        const int32_t extentRows = eastl::max(declaredRows, usedRows);
        int32_t column = slotQuery.index % columns;
        int32_t row = slotQuery.index / columns;
        if (_flipX) {
            column = columns - 1 - column;
        }
        if (_flipY) {
            row = extentRows - 1 - row;
        }
        return MakePlacement(slotQuery, {slot.x * 0.5f + static_cast<float>(column) * pitchX, slot.y * 0.5f + static_cast<float>(row) * pitchY, 0.0f});
    }

    int32_t GridZoneComponent::CountSlots(const ItemSlotQuery& query) const {
        const int64_t columns = eastl::max(_columns, 1);
        const int64_t rows = eastl::max(_rows, 0);
        const int64_t count = eastl::max(query.count, 0);
        const int64_t slots = rows > 0 ? eastl::max(rows * columns, count) : ((count + columns - 1) / columns + 1) * columns;
        return static_cast<int32_t>(eastl::min<int64_t>(slots, std::numeric_limits<int32_t>::max()));
    }

    void GridZoneComponent::SetGrid(int32_t columns, int32_t rows) {
        if (columns != _columns || rows != _rows) {
            _columns = columns;
            _rows = rows;
            Invalidate();
        }
    }

    void GridZoneComponent::SetFlip(bool flipX, bool flipY) {
        if (flipX != _flipX || flipY != _flipY) {
            _flipX = flipX;
            _flipY = flipY;
            Invalidate();
        }
    }

}  // namespace BECore
