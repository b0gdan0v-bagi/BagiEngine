#pragma once

#include <BECore/Math/Color.h>
#include <BECore/Math/Rect.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Renderer/DrawTransform.h>
#include <BECore/Renderer/ViewTransform.h>
#include <BECore/Types/Containers.h>
#include <BECore/Types/Types.h>

namespace BECore {

    class ITexture;

    /**
     * @brief One quad as IRenderer hands it to a backend (IRenderer::MayGather(), DrawQuadNow()): a rect or a texture, upright, turned or mirrored.
     *
     * The view transform and the opacity are applied already, so a backend applies neither. It points into the arguments of the draw call, so it is
     * valid only during the call that hands it over.
     */
    struct RenderQuad {
        ITexture* texture = nullptr;   ///< null: an untextured quad
        const Rect* source = nullptr;  ///< the source rect in texels, as the caller passed it; null or empty: the whole texture
        Rect destination;              ///< output pixels, before the turn
        Color color;                   ///< the fill or the tint, its alpha multiplied by the opacity
        float rotation = 0.0f;         ///< degrees, clockwise on the screen
        float pivotX = 0.0f;           ///< the point the quad turns around, in output pixels from the origin of `destination`
        float pivotY = 0.0f;
        bool flipX = false;
        bool flipY = false;
        // The call in its own units, and its view: the corners of a turned quad are made from these, so they have the same bits wherever they are made
        Rect unitRect;
        Vec2 unitPivot;
        ViewTransform view;

        /// Turned or mirrored: not the upright quad over `destination`
        [[nodiscard]] bool IsTransformed() const {
            return rotation != 0.0f || flipX || flipY;
        }

        /// The corners in output pixels, in the order of MakeTransformedQuad()
        [[nodiscard]] Array<Vec2, 4> MakeCorners() const {
            if (!IsTransformed()) {
                return {Vec2{destination.x, destination.y}, Vec2{destination.x + destination.w, destination.y}, Vec2{destination.x, destination.y + destination.h},
                        Vec2{destination.x + destination.w, destination.y + destination.h}};
            }
            Array<Vec2, 4> corners = MakeTransformedQuad(unitRect, DrawTransform{rotation, unitPivot.x, unitPivot.y});
            for (Vec2& corner : corners) {
                corner = Vec2{corner.x * view.scale + view.offsetX, corner.y * view.scale + view.offsetY};
            }
            return corners;
        }

        /// The UVs of those corners, the flips swapping them; empty for a texture without size. An untextured quad has those of the unit square
        [[nodiscard]] Optional<Array<Vec2, 4>> MakeUvs() const {
            if (texture == nullptr) {
                return Array<Vec2, 4>{Vec2{0.0f, 0.0f}, Vec2{1.0f, 0.0f}, Vec2{0.0f, 1.0f}, Vec2{1.0f, 1.0f}};
            }
            return MakeQuadUvs(*texture, source, flipX, flipY);
        }
    };

}  // namespace BECore
