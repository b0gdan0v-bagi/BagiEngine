#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore::Stress {

    /// The side of the square of the plane y = 0, around the origin, that the plants of any count stand in
    inline constexpr float kVegetationFieldSide = 48.0f;
    /// The share of the plants that are flowers and the share that are trees; the rest is grass
    inline constexpr float kVegetationFlowerShare = 0.08f;
    inline constexpr float kVegetationTreeShare = 0.002f;

    CORE_ENUM(VegetationKind, uint8_t, Grass, Flower, Tree)

    /// What one plant is and where it stands
    struct VegetationPlacement {
        VegetationKind kind = VegetationKind::Grass;
        Vec3 position;       // of the foot, y = 0
        float turn = 0.0f;   // degrees about +Y
        float scale = 1.0f;  // uniform
    };

    /**
     * @brief Plant @p index of the field, the same on every machine.
     *
     * All of it comes from the index alone, so a bigger count keeps the first plants where they are and the count changes only how close
     * they stand.
     */
    VegetationPlacement PlaceVegetation(uint32_t index);

}  // namespace BECore::Stress
