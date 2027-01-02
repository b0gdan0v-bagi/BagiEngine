#pragma once

#include <BECore/Math/Vec3d.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore::Stress {

    /// The side of the square tile of the ride, in metres, and the most its ground rises: those of assets/make_stress_terrain.py
    inline constexpr double kRideTileSize = 256.0;
    inline constexpr float kRideMaxHeight = 40.0f;
    /// The most tiles the world of the ride has, 16 km a side: a greater count makes these
    inline constexpr uint32_t kMaxRideTiles = 4096;
    /// How far the camera goes in one frame, whatever time the frame took
    inline constexpr double kRideMetresPerFrame = 2.5;

    /// Where the camera of the ride is over the ground, and the turn about +Y it looks along the path with
    struct RidePose {
        Vec3d place;
        float yaw = 0.0f;

        [[nodiscard]] bool operator==(const RidePose&) const = default;
    };

    /**
     * @brief The middle of tile @p index at height 0.
     *
     * A bigger count keeps the first tiles where they are: k * k tiles are a square, which grows by a column and a row to one side and to the other in turn.
     */
    Vec3d PlaceRideTile(uint32_t index);

    /// The camera in frame @p frame of a ride over @p count tiles: on a circle about the middle of the largest whole square of them, half as wide as it
    RidePose RideAt(uint32_t count, uint64_t frame);

}  // namespace BECore::Stress
