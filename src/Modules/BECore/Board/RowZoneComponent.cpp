#include "RowZoneComponent.h"

#include <EASTL/algorithm.h>
#include <Generated/RowZoneComponent.gen.hpp>

namespace BECore {

    namespace {

        /// The part of the room a row leaves free that goes before it
        float LeadingShare(RowZoneAlign align) {
            switch (align) {
                case RowZoneAlign::Start:
                    return 0.0f;
                case RowZoneAlign::Center:
                    return 0.5f;
                case RowZoneAlign::End:
                    return 1.0f;
            }
            return 0.0f;
        }

    }  // namespace

    ItemPlacement RowZoneComponent::PlaceSlot(const ItemSlotQuery& query) const {
        const ItemSlotQuery slotQuery = Sanitized(query);
        const Vec2 slot = ResolveSlotSize(slotQuery.itemSize);
        const float steps = static_cast<float>(slotQuery.count - 1);
        float pitch = eastl::max(slot.x + GetGap().x, 0.0f);
        float length = slot.x + steps * pitch;
        if (slotQuery.area.x > 0.0f && length > slotQuery.area.x && slotQuery.count > 1) {
            pitch = eastl::max((slotQuery.area.x - slot.x) / steps, 0.0f);
            length = slot.x + steps * pitch;
        }
        const float start = LeadingShare(_align) * (slotQuery.area.x - length);
        return MakePlacement(slotQuery, {start + slot.x * 0.5f + static_cast<float>(slotQuery.index) * pitch, slotQuery.area.y * 0.5f, 0.0f});
    }

    void RowZoneComponent::SetAlign(RowZoneAlign align) {
        if (align != _align) {
            _align = align;
            Invalidate();
        }
    }

}  // namespace BECore
