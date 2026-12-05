#pragma once

#include <BECore/Math/Color.h>
#include <BECore/Math/Vec2.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/BlendMode.h>
#include <BECore/Renderer/DrawTransform.h>
#include <BECore/Renderer/GeometryVertex.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Types/Containers.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /// The most quads one batch holds before the renderer submits it
    inline constexpr uint32_t kMaxBatchQuads = 8192;
    /// The most vertices of a batch, those of that many quads, so they stay inside a 16-bit index. Only a single draw with more goes past it, alone
    inline constexpr size_t kMaxBatchVertices = size_t{kMaxBatchQuads} * 4;

    /**
     * @brief Triangles of one texture and one blend mode that a backend submits as a single draw (IRenderer::SubmitBatch()).
     *
     * The vertices are already in output pixels: the view transform and the opacity were applied when each draw was appended,
     * and the tint is the vertex color (straight alpha). The indices make whole triangles and stay inside the vertices. A quad
     * is four vertices, indexed {0, 1, 2, 2, 1, 3} from its first.
     * The clip is not part of the batch: the renderer submits before the clip changes, so the clip in effect at submission is
     * the one every triangle was drawn under.
     */
    struct RenderBatch {
        IntrusivePtr<ITexture> texture;  ///< held for the life of the batch so a texture released before the submission does not dangle; null: the vertex colors alone
        BlendMode blend = BlendMode::Alpha;
        Vector<GeometryVertex> vertices;
        Vector<int> indices;
        uint32_t quads = 0;  ///< how many quads were appended; a geometry draw adds none

        [[nodiscard]] bool IsEmpty() const {
            return indices.empty();
        }

        /// @p corners are in output pixels, @p uvs per corner, both in the order of MakeTransformedQuad()
        void AddQuad(const Array<Vec2, 4>& corners, const Array<Vec2, 4>& uvs, const Color& color) {
            const int first = static_cast<int>(vertices.size());
            for (size_t i = 0; i < corners.size(); ++i) {
                vertices.push_back(GeometryVertex{corners[i].x, corners[i].y, color, uvs[i].x, uvs[i].y});
            }
            for (const int index : kQuadIndexOrder) {
                indices.push_back(first + index);
            }
            ++quads;
        }

        /// Empties the batch and keeps the storage, so a steady frame allocates nothing
        void Reset() {
            texture.Reset();
            vertices.clear();
            indices.clear();
            quads = 0;
        }
    };

}  // namespace BECore
