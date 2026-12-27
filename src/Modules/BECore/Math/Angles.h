#pragma once

#include <numbers>

namespace BECore {

    /// For an angle that content or a client writes in degrees and the math types take in radians
    inline constexpr float kDegreesToRadians = std::numbers::pi_v<float> / 180.0f;

    /// The way back, for showing an angle of the math types in degrees
    inline constexpr float kDegreesInOneRadian = 180.0f / std::numbers::pi_v<float>;

}  // namespace BECore
