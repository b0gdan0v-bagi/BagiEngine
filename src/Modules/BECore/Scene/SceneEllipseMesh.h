#pragma once

#include <BECore/Math/Affine2D.h>
#include <BECore/Math/Color.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Renderer/GeometryVertex.h>
#include <BECore/Types/Containers.h>
#include <BECore/UI/UIBoxMesh.h>

namespace BECore {

    /**
     * @brief The ellipse that fills a node's box, as anti-aliased triangles for IRenderer::DrawGeometry() (untextured, per-vertex alpha).
     *
     * The points are those of the ellipse in box space mapped to the scene, so any map of a node, a sheared or mirrored one too, gives the
     * matching ellipse. The feather of UIBoxMesh is added after the map, along the normal of the mapped ellipse, so it keeps its width in
     * output pixels whatever the map scales: alpha 0 outside the true edge, full alpha inside it. An ellipse too thin for the whole inner
     * half gets a narrower one, so that the inner ring never folds over itself.
     *
     * The storage is fixed: building allocates nothing.
     */
    class SceneEllipseMesh {
    public:
        static constexpr int kMaxSegments = 4 * UIBoxMesh::kMaxCornerSegments;
        static constexpr int kMaxVertices = 1 + 2 * kMaxSegments;  ///< the centre, the inner ring, the outer ring
        static constexpr int kIndicesPerSegment = 9;               ///< one triangle of the fan and two of the feather
        static constexpr int kMaxIndices = kIndicesPerSegment * kMaxSegments;

        /**
         * Replaces the mesh. @p size is the node's unscaled box, @p boxToScene its TransformComponent::GetWorld2D(), @p pixelsPerUnit the
         * output pixels in one scene unit (ViewTransform::scale). A box or a map with no area, or a number that is not finite, leaves the
         * mesh empty.
         */
        void Build(Vec2 size, const Affine2D& boxToScene, const Color& color, float pixelsPerUnit);

        [[nodiscard]] Span<const GeometryVertex> GetVertices() const {
            return {_vertices.data(), _segments > 0 ? static_cast<size_t>(1 + 2 * _segments) : 0u};
        }

        [[nodiscard]] Span<const int> GetIndices() const {
            return {_indices.data(), static_cast<size_t>(kIndicesPerSegment * _segments)};
        }

    private:
        Array<GeometryVertex, kMaxVertices> _vertices;
        Array<int, kMaxIndices> _indices;
        int _segments = 0;
    };

}  // namespace BECore
