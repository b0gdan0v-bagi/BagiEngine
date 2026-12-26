#pragma once

#include <BECore/Board/ItemZoneComponent.h>

namespace BECore {

    /**
     * @brief The slots on top of each other: slot 0 in the middle of the area (at the zone's origin where it has none) and every next level one step further
     *
     * The step moves across the zone and, in z, up from its plane. The gap is not used.
     */
    class StackZoneComponent : public ItemZoneComponent {
        BE_CLASS(StackZoneComponent, ICON = copy, CATEGORY = logic)
    public:
        StackZoneComponent() = default;
        ~StackZoneComponent() override = default;

        [[nodiscard]] ItemPlacement PlaceSlot(const ItemSlotQuery& query) const override;

        BE_CPP_ONLY("a script writes the fields stepX, stepY, stepZ") void SetStep(const Vec3& step);

    private:
        BE_REFLECT_FIELD float _stepX = 0.0f;
        BE_REFLECT_FIELD float _stepY = 0.0f;
        BE_REFLECT_FIELD float _stepZ = 0.0f;
    };

}  // namespace BECore
