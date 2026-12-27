#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/Renderer/Render3D/Camera3D.h>
#include <BECore/Utils/EnumUtils.h>
#include <limits>

namespace BECore {

    /// Where a framing camera stands, in world axes: `Front` is on the +Z side and looks along -Z
    CORE_ENUM(FramingView, uint8_t, Corner, Front, Back, Left, Right, Top)

    /// An axis-aligned box that grows by the points added to it; empty before the first
    struct FramingBounds {
        Vec3 min{std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
        Vec3 max{std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest()};

        void Add(const Vec3& point);

        [[nodiscard]] bool IsEmpty() const {
            return min.x > max.x;
        }
    };

    /// The direction from what is framed to the camera, of length 1
    [[nodiscard]] Vec3 FramingDirection(FramingView view);

    /// The world's up for a camera that stands in @p direction from its target; another axis where the direction is nearly vertical
    [[nodiscard]] Vec3 FramingUp(const Vec3& direction);

    /**
     * @brief A camera that stands in @p direction from the middle of @p bounds and holds all of it in a picture of @p aspect (width over height), between its near and far planes
     *
     * @p direction has length 1; the far plane is at least @p farPlane, so what is behind the framed thing stays.
     */
    [[nodiscard]] Camera3D FrameBounds(const FramingBounds& bounds, const Vec3& direction, float fovYRadians, float aspect, float farPlane);

}  // namespace BECore
