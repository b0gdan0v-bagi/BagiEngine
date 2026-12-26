#pragma once

#include <BECore/Board/ItemZoneComponent.h>

namespace BECore {

    /**
     * @brief The slots on the ellipse inscribed in the area, spread evenly in angle; a zone with no size has them all at its origin
     *
     * An angle of 0 degrees is to the right and a positive one goes clockwise on the screen. A full sweep (360 either way, more is the same) shares the
     * turn among the slots, so the last stops short of the first; a smaller one puts the first slot at its start and the last at its end. With
     * `faceCentre` an item is turned so that its top points at the middle of the ring, else it stays upright. The gap is not used.
     */
    class RingZoneComponent : public ItemZoneComponent {
        BE_CLASS(RingZoneComponent, ICON = rotate - cw, CATEGORY = logic)
    public:
        RingZoneComponent() = default;
        ~RingZoneComponent() override = default;

        [[nodiscard]] ItemPlacement PlaceSlot(const ItemSlotQuery& query) const override;
        /// The slots of its items, at least one: another slot would move them all
        [[nodiscard]] int32_t CountSlots(const ItemSlotQuery& query) const override;

        BE_CPP_ONLY("a script writes the fields startDegrees, sweepDegrees") void SetArc(float startDegrees, float sweepDegrees);
        BE_CPP_ONLY("a script writes the field faceCentre") void SetFaceCentre(bool faceCentre);

    private:
        BE_REFLECT_FIELD float _startDegrees = 0.0f;
        BE_REFLECT_FIELD float _sweepDegrees = 360.0f;
        BE_REFLECT_FIELD bool _faceCentre = false;
    };

}  // namespace BECore
