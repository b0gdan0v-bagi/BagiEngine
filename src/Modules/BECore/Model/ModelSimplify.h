#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Model/ModelData.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /// The most triangles around a place that is still collapsed away or onto: what bounds the work of one vertex on a hostile mesh
    inline constexpr uint32_t kMaxSimplifyValence = 64;

    /// The attributes of a mesh by vertex, and its triangles. An attribute whose length is not that of `positions` counts as absent
    struct ModelMeshView {
        Span<const Vec3> positions;
        Span<const Vec3> normals;
        Span<const Vec2> uvs;
        Span<const ModelSkinInfluence> influences;
        Span<const uint32_t> indices;  ///< three per triangle
    };

    /// The triangles of a mesh that cover something, over its vertices welded by exact equality of position
    struct ModelTriangles {
        Vector<uint32_t> places;   ///< per vertex: the id of where it stands, equal for vertices at the same position
        Vector<uint32_t> corners;  ///< three vertices per triangle, in the order of the mesh
        uint32_t placeCount = 0;
    };

    /// @p mesh without the triangles that have an index out of range, a position that is not finite, two corners at one place or no area
    [[nodiscard]] ModelTriangles WeldModelTriangles(const ModelMeshView& mesh);

    /**
     * @brief Fewer triangles over a subset of the vertices of @p mesh, so no position, UV, normal or weight is ever invented.
     *
     * Edges are collapsed onto one of their ends, the cheapest first by the quadric error. An open border and a UV seam move only along
     * themselves, no face turns over and no edge becomes non-manifold, and every connected piece keeps a triangle. Where that leaves no
     * collapse, more than @p targetTriangles are answered. The same input gives the same answer.
     *
     * @return three indices per triangle into the vertices of @p mesh, degenerate triangles left out
     */
    [[nodiscard]] Vector<uint32_t> SimplifyModelMesh(const ModelMeshView& mesh, size_t targetTriangles);

}  // namespace BECore
