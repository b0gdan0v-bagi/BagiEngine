#pragma once

#include <numbers>

namespace BECore {

    /// For an angle that content or a client writes in degrees and the math types take in radians
    inline constexpr float kDegreesToRadians = std::numbers::pi_v<float> / 180.0f;

}  // namespace BECore
