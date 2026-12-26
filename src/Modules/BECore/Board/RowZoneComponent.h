#pragma once

#include <BECore/Board/ItemZoneComponent.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore {

    /// Where a row stands along the width of its zone, and which end of it stays put in a zone with no width
    CORE_ENUM(RowZoneAlign, uint8_t, Start, Center, End)

    /**
     * @brief The slots side by side, left to right, centred on the middle of the zone's height
     *
     * Start puts the left end of the row at the left side of the area, Center centres it, End puts its right end at the right side; without a width the
     * area is the line x = 0. A row longer than a bounded width squeezes into it: the first and the last slot touch the sides and the rest share the room.
     */
    class RowZoneComponent : public ItemZoneComponent {
        BE_CLASS(RowZoneComponent, ICON = list, CATEGORY = logic)
    public:
        RowZoneComponent() = default;
        ~RowZoneComponent() override = default;

        [[nodiscard]] ItemPlacement PlaceSlot(const ItemSlotQuery& query) const override;

        BE_CPP_ONLY("a script writes the field align") void SetAlign(RowZoneAlign align);

    private:
        BE_REFLECT_FIELD RowZoneAlign _align = RowZoneAlign::Start;
    };

}  // namespace BECore
