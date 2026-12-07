#include "RingZoneComponent.h"

#include <EASTL/algorithm.h>
#include <Generated/RingZoneComponent.gen.hpp>
#include <cmath>
#include <numbers>

namespace BECore {

    namespace {

        constexpr float kFullTurnDegrees = 360.0f;
        constexpr float kRadiansPerDegree = std::numbers::pi_v<float> / 180.0f;

    }  // namespace

    ItemPlacement RingZoneComponent::PlaceSlot(const ItemSlotQuery& query) const {
        const ItemSlotQuery slotQuery = Sanitized(query);
        const float sweep = eastl::clamp(FiniteOrZero(_sweepDegrees), -kFullTurnDegrees, kFullTurnDegrees);
        const int32_t steps = std::abs(sweep) >= kFullTurnDegrees ? slotQuery.count : slotQuery.count - 1;
        const float along = steps > 0 ? sweep * (static_cast<float>(slotQuery.index) / static_cast<float>(steps)) : 0.0f;
        const float angle = (FiniteOrZero(_startDegrees) + along) * kRadiansPerDegree;
        const float cosine = std::cos(angle);
        const float sine = std::sin(angle);
        const Vec2 radius = slotQuery.area * 0.5f;

        ItemPlacement placement = MakePlacement(slotQuery, {radius.x + radius.x * cosine, radius.y + radius.y * sine, 0.0f});
        if (_faceCentre) {
            // A ring with no ellipse still says which way each slot lies: that of a circle
            const Vec2 shape = radius.x > 0.0f && radius.y > 0.0f ? radius : Vec2{1.0f, 1.0f};
            // The turn that takes the top of the item, (0, -1), onto the way to the middle, (-shape.x * cosine, -shape.y * sine)
            placement.rotation = Quat::FromAxisAngle({0.0f, 0.0f, 1.0f}, std::atan2(-shape.x * cosine, shape.y * sine));
        }
        return placement;
    }

    int32_t RingZoneComponent::CountSlots(const ItemSlotQuery& query) const {
        return eastl::max(query.count, 1);
    }

    void RingZoneComponent::SetArc(float startDegrees, float sweepDegrees) {
        if (startDegrees != _startDegrees || sweepDegrees != _sweepDegrees) {
            _startDegrees = startDegrees;
            _sweepDegrees = sweepDegrees;
            Invalidate();
        }
    }

    void RingZoneComponent::SetFaceCentre(bool faceCentre) {
        if (faceCentre != _faceCentre) {
            _faceCentre = faceCentre;
            Invalidate();
        }
    }

}  // namespace BECore
