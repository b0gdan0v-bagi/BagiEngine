#pragma once

#include <BECore/Math/Color.h>
#include <BECore/Math/Vec2.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/BlendMode.h>
#include <BECore/Renderer/DrawTransform.h>
#include <BECore/Renderer/GeometryVertex.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Renderer/SpriteVertexData.h>
#include <BECore/Types/Containers.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    class MaterialResource;

    /// The most quads one batch holds before the renderer submits it
    inline constexpr uint32_t kMaxBatchQuads = 8192;
    /// The most vertices of a batch, those of that many quads, so they stay inside a 16-bit index. Only a single draw with more goes past it, alone
    inline constexpr size_t kMaxBatchVertices = size_t{kMaxBatchQuads} * 4;

    /**
     * @brief Triangles of one texture, one sprite material and one blend mode that a backend submits as a single draw (IRenderer::SubmitBatch()).
     *
     * The vertices are already in output pixels: the view transform and the opacity were applied when each draw was appended,
     * and the tint is the vertex color (straight alpha). The indices make whole triangles and stay inside the vertices. A quad
     * is four vertices, indexed {0, 1, 2, 2, 1, 3} from its first.
     * The clip is not part of the batch: the renderer submits before the clip changes, so the clip in effect at submission is
     * the one every triangle was drawn under.
     */
    struct RenderBatch {
        // Out of line: the material is only declared here
        RenderBatch();
        ~RenderBatch();
        RenderBatch(const RenderBatch&);
        RenderBatch(RenderBatch&&) noexcept;
        RenderBatch& operator=(const RenderBatch&);
        RenderBatch& operator=(RenderBatch&&) noexcept;

        IntrusivePtr<ITexture> texture;  ///< held for the life of the batch so a texture released before the submission does not dangle; null: the vertex colors alone
        /// The sprite material the triangles are drawn with, held as the texture is; null: a plain batch. Only a backend that says
        /// IRenderer::CanDrawMaterials() is handed one
        IntrusivePtr<MaterialResource> material;
        BlendMode blend = BlendMode::Alpha;
        Vector<GeometryVertex> vertices;
        Vector<SpriteVertexData> data;  ///< with a material: one per vertex, in the order of `vertices`; else empty
        Vector<int> indices;
        uint32_t quads = 0;  ///< how many quads were appended; a geometry draw adds none

        [[nodiscard]] bool IsEmpty() const {
            return indices.empty();
        }

        /// @p corners are in output pixels, @p uvs per corner, both in the order of MakeTransformedQuad(). @p values are the per-sprite values of the
        /// material, when the batch has one
        void AddQuad(const Array<Vec2, 4>& corners, const Array<Vec2, 4>& uvs, const Color& color, const Vec4& values = {}) {
            const int first = static_cast<int>(vertices.size());
            for (size_t i = 0; i < corners.size(); ++i) {
                vertices.push_back(GeometryVertex{corners[i].x, corners[i].y, color, uvs[i].x, uvs[i].y});
            }
            for (const int index : kQuadIndexOrder) {
                indices.push_back(first + index);
            }
            ++quads;
            if (material) {
                AddMaterialData(static_cast<size_t>(first), values);
            }
        }

        /// With a material, gives the vertices from @p first on, those of one primitive, their data: the uv bounds over all of them and @p values.
        /// Without one, nothing
        void AddMaterialData(size_t first, const Vec4& values);

        /// Empties the batch and keeps the storage, so a steady frame allocates nothing
        void Reset();
    };

}  // namespace BECore
