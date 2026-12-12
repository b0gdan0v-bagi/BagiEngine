#pragma once

#include <BECore/Math/Color.h>
#include <cstdint>

/**
 * @file PhysicsDebugStyle.h
 * @brief What the debug draws of the 2D and the 3D world share, so both read alike
 */

namespace BECore {

    /// The width of a line in output pixels. The SDL software renderer truncates the corners of a triangle to whole pixels: a narrower line could vanish there
    inline constexpr float kDebugLinePixels = 1.5f;
    /// The segments of a full circle
    inline constexpr int kDebugCircleSegments = 24;

    /// The opaque colour of a number written 0xRRGGBB, as the values of b2HexColor are
    [[nodiscard]] inline Color ToDebugColor(uint32_t rgb) {
        return {static_cast<uint8_t>(rgb >> 16), static_cast<uint8_t>(rgb >> 8), static_cast<uint8_t>(rgb), 255};
    }

}  // namespace BECore
