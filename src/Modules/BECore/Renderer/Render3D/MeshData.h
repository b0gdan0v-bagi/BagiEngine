#pragma once

#include <BECore/Renderer/Render3D/Vertex3D.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /// A triangle mesh in memory: counter-clockwise triangles are the front faces (the pipeline culls the back ones)
    struct MeshData {
        Vector<Vertex3D> vertices;
        Vector<uint32_t> indices;  ///< three per triangle, into `vertices`
    };

    /// A cube of side 1 centered on the origin: four vertices per face, so each face has its own normal and one UV square
    [[nodiscard]] MeshData MakeUnitCube();

    /// A box in two meshes, so each takes a material of its own
    struct BoxMeshData {
        MeshData body;  ///< every side but the face, and all the rounding; each side maps the whole texture over its own extent, upright on the four upright sides
        MeshData face;  ///< the flat rectangle of the +Y side with a texture square of its own: u along +X, v along +Z. Empty when the rounding leaves nothing flat
    };

    /// The range of `segments` of MakeRoundedBox: the steps of one half of an edge's arc (each of the two sides of the edge rounds its own half)
    constexpr uint32_t kMinRoundedBoxSegments = 1;
    constexpr uint32_t kMaxRoundedBoxSegments = 16;

    // The shapes below are built at their real size (a node scale would stretch a rounding out of its circle), centered on the origin.
    // A size with a component that is not positive gives empty meshes.

    [[nodiscard]] BoxMeshData MakeBox(const Vec3& size);

    /// @p radius is clamped to half the smallest side (0 or less gives MakeBox), @p segments to the range above
    [[nodiscard]] BoxMeshData MakeRoundedBox(const Vec3& size, float radius, uint32_t segments);

    /// A one-sided rectangle in XZ that faces +Y: @p size.x along X, @p size.y along Z; u along +X, v along +Z
    [[nodiscard]] MeshData MakePlane(const Vec2& size);

}  // namespace BECore
