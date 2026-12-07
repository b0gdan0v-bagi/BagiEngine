#pragma once

#include <BECore/Math/Vec3.h>
#include <cstdint>

namespace BECore::Stress {

    /// The side of the square of the floor plane, around the origin, that the characters of any count stand in
    inline constexpr float kCrowdFieldSide = 12.0f;
    /// The largest scale of a character, however few there are
    inline constexpr float kCrowdMaxScale = 2.0f;
    /// Of the figure (`assets/models/crowd_figure.glb`) at a scale of 1 whatever it plays: how high it reaches, a raised arm included, and
    /// how far from its middle to the sides
    inline constexpr float kCrowdFigureHeight = 2.0f;
    inline constexpr float kCrowdFigureReach = 0.75f;
    /// One character of this many waves over its base clip
    inline constexpr uint32_t kCrowdWaveEvery = 3;
    /// How far a character is turned from facing +Z, in radians, either way
    inline constexpr float kCrowdMaxHeading = 0.6f;

    /// Where one character of the crowd is and what it plays
    struct CrowdPlacement {
        Vec3 position;           // of the feet, on the floor plane y = 0
        float scale = 0.0f;      // uniform
        float heading = 0.0f;    // radians about Y; 0 faces +Z
        bool walks = false;      // the base clip is the walk, not the idle
        bool waves = false;      // a wave on the upper body over the base
        float startTime = 0.0f;  // seconds into its clips, so the crowd is not in step
        float speed = 0.0f;      // of its clips
    };

    /**
     * @brief The place of character @p index of @p count, the same on every machine.
     *
     * The characters stand in the cells of a square grid that covers the field, filled row by row, and are small enough for their cell, so
     * camera, light and shadow need not follow the count. What a character plays depends on its index alone.
     */
    CrowdPlacement PlaceCharacter(uint32_t index, uint32_t count);

}  // namespace BECore::Stress
