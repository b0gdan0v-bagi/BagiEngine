#include "ItemZoneComponent.h"

#include <BECore/Math/NumberUtils.h>
#include <EASTL/algorithm.h>
#include <Generated/ItemZoneComponent.gen.hpp>
#include <cmath>

namespace BECore {

    namespace {

        float SideOf(float side) {
            return std::isfinite(side) && side > 0.0f ? side : 0.0f;
        }

        float ScaleToSlot(float slot, float item) {
            return item > 0.0f ? slot / item : 1.0f;
        }

    }  // namespace

    int32_t ItemZoneComponent::CountSlots(const ItemSlotQuery& query) const {
        return eastl::clamp(query.count, 0, std::numeric_limits<int32_t>::max() - 1) + 1;
    }

    Vec2 ItemZoneComponent::GetSlotSize() const {
        return {SideOf(_slotWidth), SideOf(_slotHeight)};
    }

    int32_t ItemZoneComponent::GetPreviewCount() const {
        return eastl::clamp(_previewCount, 0, kMaxPreviewCount);
    }

    void ItemZoneComponent::SetSlotSize(Vec2 size) {
        if (size != Vec2{_slotWidth, _slotHeight}) {
            _slotWidth = size.x;
            _slotHeight = size.y;
            Invalidate();
        }
    }

    void ItemZoneComponent::SetGap(Vec2 gap) {
        if (gap != Vec2{_gapX, _gapY}) {
            _gapX = gap.x;
            _gapY = gap.y;
            Invalidate();
        }
    }

    ItemSlotQuery ItemZoneComponent::Sanitized(const ItemSlotQuery& query) {
        // One below the limit, so that the count above the last index still fits
        const int32_t index = eastl::clamp(query.index, 0, std::numeric_limits<int32_t>::max() - 1);
        return {.index = index, .count = eastl::max(query.count, index + 1), .area = {SideOf(query.area.x), SideOf(query.area.y)}, .itemSize = {SideOf(query.itemSize.x), SideOf(query.itemSize.y)}};
    }

    float ItemZoneComponent::FiniteOrZero(float value) {
        return FiniteOr(value, 0.0f);
    }

    Vec2 ItemZoneComponent::ResolveSlotSize(Vec2 itemSize) const {
        const Vec2 slot = GetSlotSize();
        return {slot.x > 0.0f ? slot.x : SideOf(itemSize.x), slot.y > 0.0f ? slot.y : SideOf(itemSize.y)};
    }

    Vec2 ItemZoneComponent::GetGap() const {
        return {FiniteOrZero(_gapX), FiniteOrZero(_gapY)};
    }

    ItemPlacement ItemZoneComponent::MakePlacement(const ItemSlotQuery& query, const Vec3& centre) const {
        const Vec2 slot = ResolveSlotSize(query.itemSize);
        ItemPlacement placement;
        placement.position = centre;
        placement.scale = {ScaleToSlot(slot.x, query.itemSize.x), ScaleToSlot(slot.y, query.itemSize.y), 1.0f};
        return placement;
    }

}  // namespace BECore
