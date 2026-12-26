#pragma once

#include <BECore/Board/ItemZoneComponent.h>
#include <cstdint>

namespace BECore {

    /**
     * @brief The slots in rows of `columns`, filled left to right and top to bottom from the top left corner of the zone
     *
     * `rows` 0 lets the grid grow downwards. With `rows` set, more rows than that squeeze into the height of the area (of the declared rows where the zone
     * has no height). A flip mirrors the grid within its own extent: `columns` wide and `rows` high (the rows in use where `rows` is 0 or exceeded, so a
     * flipped grid that is to stay put declares its rows). Fewer than one column is one.
     */
    class GridZoneComponent : public ItemZoneComponent {
        BE_CLASS(GridZoneComponent, ICON = layout - grid, CATEGORY = logic)
    public:
        GridZoneComponent() = default;
        ~GridZoneComponent() override = default;

        [[nodiscard]] ItemPlacement PlaceSlot(const ItemSlotQuery& query) const override;
        /// Every cell of the declared rows, and those of items beyond them; a grid that grows has the rows in use and one more
        [[nodiscard]] int32_t CountSlots(const ItemSlotQuery& query) const override;

        BE_CPP_ONLY("a script writes the fields columns, rows") void SetGrid(int32_t columns, int32_t rows);
        BE_CPP_ONLY("a script writes the fields flipX, flipY") void SetFlip(bool flipX, bool flipY);

        BE_CPP_ONLY("a script reads the field flipX") [[nodiscard]] bool IsFlippedX() const {
            return _flipX;
        }
        BE_CPP_ONLY("a script reads the field flipY") [[nodiscard]] bool IsFlippedY() const {
            return _flipY;
        }

    private:
        BE_REFLECT_FIELD int32_t _columns = 1;
        BE_REFLECT_FIELD int32_t _rows = 0;
        BE_REFLECT_FIELD bool _flipX = false;
        BE_REFLECT_FIELD bool _flipY = false;
    };

}  // namespace BECore
