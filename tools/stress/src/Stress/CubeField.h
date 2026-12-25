#pragma once

#include <BECore/Math/Color.h>
#include <BECore/Math/Vec3.h>
#include <cstdint>
#include <numbers>

namespace BECore::Stress {

    /// The side of the square of the floor plane, around the origin, that the cubes of any count stand in, in a world of one view
    inline constexpr float kCubeFieldSide = 12.0f;
    /// The largest side of a cube, however few there are
    inline constexpr float kCubeMaxSide = 1.8f;
    /// The turn of a cube about its upright axis, in radians per second, either way round
    inline constexpr float kCubeMinRate = 0.4f;
    inline constexpr float kCubeMaxRate = 2.0f;
    inline constexpr double kFullTurnRadians = 2.0 * std::numbers::pi;

    /// Where one cube is and how it turns
    struct CubePlacement {
        Vec3 position;       // the centre, above the floor plane y = 0
        float side = 0.0f;   // the length of an edge
        Color tint;          // opaque
        float phase = 0.0f;  // radians at time 0
        float rate = 0.0f;   // radians per second
    };

    /**
     * @brief The place of cube @p index of @p count in a field @p world times as wide as that of one view, the same on every machine.
     *
     * The cubes stand in the cells of a square grid that covers the field, filled row by row, so no two share a place and none reaches into
     * another's cell however it is turned. The grid follows the count, so camera, light and shadow need not; tint, phase and rate depend on
     * the index alone.
     */
    CubePlacement PlaceCube(uint32_t index, uint32_t count, uint32_t world = 1);

}  // namespace BECore::Stress
