#pragma once

#include <BECore/Math/Rect.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Types/Containers.h>
#include <BECore/Types/Types.h>

namespace BECore {

    class ITexture;

    /**
     * @brief A rotation about a point and a mirror for IRenderer::DrawTransformedRect() and DrawTransformedTexture().
     */
    struct DrawTransform {
        float rotation = 0.0f;  ///< degrees, clockwise on the screen (y points down)
        float pivotX = 0.0f;    ///< the point the draw turns around: absolute, in the units of the draw call (not relative to the rect)
        float pivotY = 0.0f;
        bool flipX = false;  ///< mirrors the picture about its own center, left to right; independent of the rotation
        bool flipY = false;  ///< the same, top to bottom

        [[nodiscard]] constexpr bool IsIdentity() const {
            return rotation == 0.0f && !flipX && !flipY;
        }
    };

    /// The four corners of a rect turned about the pivot of @p transform, in the order top-left, top-right, bottom-left, bottom-right
    /// of the unrotated rect (the order of the two triangles {0, 1, 2} and {2, 1, 3}). Flips are not part of the corners: they are the UVs.
    [[nodiscard]] Array<Vec2, 4> MakeTransformedQuad(const Rect& rect, const DrawTransform& transform);

    /// The two triangles over four corners in the order of MakeTransformedQuad(), for IRenderer::DrawGeometry()
    inline constexpr Array<int, 6> kQuadIndexOrder = {0, 1, 2, 2, 1, 3};

    /// The UVs of those corners for @p srcRect over the texture size (the whole texture when the rect is null or empty), the flips
    /// swapping them; empty for a texture without size
    [[nodiscard]] Optional<Array<Vec2, 4>> MakeQuadUvs(const ITexture& texture, const Rect* srcRect, bool flipX, bool flipY);

}  // namespace BECore
