#pragma once

#include <BECore/Math/Rect.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <algorithm>
#include <cstdint>

namespace BECore {

    /// TransformRect: the box of the node. Rect: an explicit rect. Circle and Ellipse: inscribed in the explicit rect, or in the
    /// node's box when there is none (a circle has the shorter side as its diameter, centered)
    CORE_ENUM(PointerShapeKind, uint8_t, TransformRect, Rect, Circle, Ellipse)

    /**
     * @brief The area of a scene target that takes a pointer, in scene units. Pure code.
     *
     * An explicit rect is in scene space and never turns. A shape without one is in the node's box and turns and scales with it: the caller asks Contains() in
     * the space where that box is a plain rect (NodeBox::Unturn).
     *
     * Edges count as inside, like the rect test of a clip. A shape of zero or negative size contains nothing, and so does a
     * point that is not a number.
     */
    struct PointerShape {
        PointerShapeKind kind = PointerShapeKind::TransformRect;
        Optional<Rect> rect;  ///< used by Rect always, and by Circle and Ellipse when set

        [[nodiscard]] static PointerShape InRect(const Rect& area) {
            return PointerShape{PointerShapeKind::Rect, area};
        }

        [[nodiscard]] static PointerShape CircleIn(const Rect& area) {
            return PointerShape{PointerShapeKind::Circle, area};
        }

        [[nodiscard]] static PointerShape EllipseIn(const Rect& area) {
            return PointerShape{PointerShapeKind::Ellipse, area};
        }

        /// True when the area is the explicit @p rect and not the node's box
        [[nodiscard]] bool HasOwnRect() const {
            return kind != PointerShapeKind::TransformRect && rect.has_value();
        }

        /// @param nodeRect the node's box in the space of the point; a shape with its own rect does not read it
        [[nodiscard]] bool Contains(const Rect& nodeRect, float x, float y) const {
            const Rect& area = HasOwnRect() ? *rect : nodeRect;
            if (!(area.w > 0.0f && area.h > 0.0f)) {
                return false;
            }
            switch (kind) {
                case PointerShapeKind::Circle: {
                    const float radius = std::min(area.w, area.h) * 0.5f;
                    const float dx = x - (area.x + area.w * 0.5f);
                    const float dy = y - (area.y + area.h * 0.5f);
                    return dx * dx + dy * dy <= radius * radius;
                }
                case PointerShapeKind::Ellipse: {
                    const float rx = area.w * 0.5f;
                    const float ry = area.h * 0.5f;
                    const float nx = (x - (area.x + rx)) / rx;
                    const float ny = (y - (area.y + ry)) / ry;
                    return nx * nx + ny * ny <= 1.0f;
                }
                case PointerShapeKind::TransformRect:
                case PointerShapeKind::Rect:
                    break;
            }
            return x >= area.x && x <= area.x + area.w && y >= area.y && y <= area.y + area.h;
        }
    };

}  // namespace BECore
