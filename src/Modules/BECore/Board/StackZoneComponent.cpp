#include "StackZoneComponent.h"

#include <BECore/Math/NumberUtils.h>
#include <Generated/StackZoneComponent.gen.hpp>

namespace BECore {

    ItemPlacement StackZoneComponent::PlaceSlot(const ItemSlotQuery& query) const {
        const ItemSlotQuery slotQuery = Sanitized(query);
        const Vec3 base{slotQuery.area.x * 0.5f, slotQuery.area.y * 0.5f, 0.0f};
        const Vec3 step{BECore::FiniteOrZero(_stepX), BECore::FiniteOrZero(_stepY), BECore::FiniteOrZero(_stepZ)};
        return MakePlacement(slotQuery, base + step * static_cast<float>(slotQuery.index));
    }

    void StackZoneComponent::SetStep(const Vec3& step) {
        if (step != Vec3{_stepX, _stepY, _stepZ}) {
            _stepX = step.x;
            _stepY = step.y;
            _stepZ = step.z;
            Invalidate();
        }
    }

}  // namespace BECore
