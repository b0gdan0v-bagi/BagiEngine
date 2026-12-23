#include <BECore/Renderer/Render3D/MeshData.h>
#include <cmath>
#include <numbers>

namespace BECore {

    namespace {

        constexpr float kHalfSide = 0.5f;
        constexpr size_t kCubeFaceCount = 6;
        constexpr size_t kFaceCorners = 4;

        /// A face is its outward normal and two axes with `u x v == normal`, so the corners (-u -v), (+u -v), (+u +v), (-u +v) run counter-clockwise seen from outside
        struct CubeFace {
            Vec3 normal;
            Vec3 u;
            Vec3 v;
        };

        constexpr Array<CubeFace, kCubeFaceCount> kCubeFaces = {{
            {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}},
            {{-1, 0, 0}, {0, 0, 1}, {0, 1, 0}},
            {{0, 1, 0}, {0, 0, 1}, {1, 0, 0}},
            {{0, -1, 0}, {1, 0, 0}, {0, 0, 1}},
            {{0, 0, 1}, {1, 0, 0}, {0, 1, 0}},
            {{0, 0, -1}, {0, 1, 0}, {1, 0, 0}},
        }};

        struct CubeCorner {
            float u;
            float v;
            Vec2 uv;
        };

        /// v up in the face is the top of the texture
        constexpr Array<CubeCorner, kFaceCorners> kCubeCorners = {{
            {-kHalfSide, -kHalfSide, {0.0f, 1.0f}},
            {kHalfSide, -kHalfSide, {1.0f, 1.0f}},
            {kHalfSide, kHalfSide, {1.0f, 0.0f}},
            {-kHalfSide, kHalfSide, {0.0f, 0.0f}},
        }};

        constexpr Array<uint32_t, 6> kFaceTriangleCorners = {0, 1, 2, 0, 2, 3};

        constexpr Vec3 kUpAxis{0, 1, 0};

        /// A step of MakeRoundedBox() is half of the arc of a half edge: so many of them go around a circle, and half as many from pole to pole
        constexpr uint32_t kSphereSegmentsPerStep = 8;
        constexpr uint32_t kSphereRingsPerStep = kSphereSegmentsPerStep / 2;

        /// The faces of the sized boxes: `u` is the right and `v` the up of a texture seen from outside, so it stands upright on the four upright sides
        constexpr Array<CubeFace, kCubeFaceCount> kBoxSides = {{
            {{1, 0, 0}, {0, 0, -1}, {0, 1, 0}},
            {{-1, 0, 0}, {0, 0, 1}, {0, 1, 0}},
            {kUpAxis, {1, 0, 0}, {0, 0, -1}},
            {{0, -1, 0}, {1, 0, 0}, {0, 0, 1}},
            {{0, 0, 1}, {1, 0, 0}, {0, 1, 0}},
            {{0, 0, -1}, {-1, 0, 0}, {0, 1, 0}},
        }};

        constexpr float kHalfEdgeArc = std::numbers::pi_v<float> * 0.25f;

        /// A grid line across a side: where the center of the rounding is, and how far toward the neighbor side the surface has turned there
        struct SideSample {
            float offset;
            float slope;  ///< the tangent of the turn

            bool operator==(const SideSample&) const = default;
        };

        /// Two arcs of `steps` steps and the two lines at the borders of the flat part
        constexpr size_t kMaxSideSamples = 2 * (kMaxRoundedBoxSegments + 1);

        using SideSamples = Array<SideSample, kMaxSideSamples>;

        /// The first `2 * (steps + 1)` samples, ascending; the cell `steps` is the flat part. With no steps these are the two edges of a sharp box
        SideSamples MakeSideSamples(float flatHalf, uint32_t steps) {
            SideSamples samples{};
            for (uint32_t i = 0; i <= steps; ++i) {
                const float turn = steps == 0 ? 0.0f : kHalfEdgeArc * static_cast<float>(i) / static_cast<float>(steps);
                const float slope = std::tan(turn);
                samples[steps - i] = {-flatHalf, -slope};
                samples[steps + 1 + i] = {flatHalf, slope};
            }
            return samples;
        }

        float Extent(const Vec3& size, const Vec3& axis) {
            return std::abs(Dot(size, axis));
        }

        /// The cell between the samples (@p column, @p row) and the next ones, of a grid of @p width vertices a row that starts at @p first
        void AppendCell(MeshData& mesh, uint32_t first, uint32_t width, uint32_t column, uint32_t row) {
            const uint32_t lower = first + row * width + column;
            const Array<uint32_t, kFaceCorners> corners = {lower, lower + 1, lower + width + 1, lower + width};
            for (const uint32_t corner : kFaceTriangleCorners) {
                mesh.indices.push_back(corners[corner]);
            }
        }

        /// A side of the box and its half of the rounding along each edge. The flat part of the +Y side is the face and is left out
        void AppendBoxSide(MeshData& mesh, const CubeFace& side, const Vec3& size, float radius, uint32_t steps) {
            const float width = Extent(size, side.u);
            const float height = Extent(size, side.v);
            const float depth = Extent(size, side.normal);
            const SideSamples columns = MakeSideSamples(width * kHalfSide - radius, steps);
            const SideSamples rows = MakeSideSamples(height * kHalfSide - radius, steps);
            const uint32_t count = 2 * (steps + 1);

            const uint32_t first = static_cast<uint32_t>(mesh.vertices.size());
            for (uint32_t row = 0; row < count; ++row) {
                for (uint32_t column = 0; column < count; ++column) {
                    const Vec3 normal = (side.normal + side.u * columns[column].slope + side.v * rows[row].slope).Normalized();
                    const Vec3 center = side.normal * (depth * kHalfSide - radius) + side.u * columns[column].offset + side.v * rows[row].offset;
                    const Vec3 position = center + normal * radius;
                    const Vec2 uv{kHalfSide + Dot(position, side.u) / width, kHalfSide - Dot(position, side.v) / height};
                    mesh.vertices.push_back(Vertex3D{position, normal, uv});
                }
            }

            const bool isFaceSide = side.normal == kUpAxis;
            for (uint32_t row = 0; row + 1 < count; ++row) {
                for (uint32_t column = 0; column + 1 < count; ++column) {
                    // A side rounded all the way has no flat part: its two border lines coincide
                    const bool isEmpty = columns[column] == columns[column + 1] || rows[row] == rows[row + 1];
                    const bool isFace = isFaceSide && column == steps && row == steps;
                    if (!isEmpty && !isFace) {
                        AppendCell(mesh, first, count, column, row);
                    }
                }
            }
        }

        /// A rectangle that faces +Y at @p height, with a whole texture on it: u along +X, v along +Z
        MeshData MakeTopRect(float halfWidth, float height, float halfDepth) {
            MeshData mesh;
            mesh.vertices.reserve(kFaceCorners);
            for (const CubeCorner& corner : kCubeCorners) {
                const Vec3 position{corner.u * 2.0f * halfWidth, height, -corner.v * 2.0f * halfDepth};
                mesh.vertices.push_back(Vertex3D{position, kUpAxis, corner.uv});
            }
            mesh.indices.assign(kFaceTriangleCorners.begin(), kFaceTriangleCorners.end());
            return mesh;
        }

        /// @p radius is within half the smallest side; `steps` is 0 exactly for a sharp box
        BoxMeshData MakeBoxParts(const Vec3& size, float radius, uint32_t steps) {
            BoxMeshData box;
            if (!(size.x > 0.0f && size.y > 0.0f && size.z > 0.0f)) {
                return box;
            }
            for (const CubeFace& side : kBoxSides) {
                // Of a sharp box the +Y side is the face alone
                if (steps > 0 || side.normal != kUpAxis) {
                    AppendBoxSide(box.body, side, size, radius, steps);
                }
            }
            const float flatHalfWidth = size.x * kHalfSide - radius;
            const float flatHalfDepth = size.z * kHalfSide - radius;
            if (flatHalfWidth > 0.0f && flatHalfDepth > 0.0f) {
                box.face = MakeTopRect(flatHalfWidth, size.y * kHalfSide, flatHalfDepth);
            }
            return box;
        }

    }  // namespace

    MeshData MakeUnitCube() {
        MeshData mesh;
        mesh.vertices.reserve(kCubeFaceCount * kFaceCorners);
        mesh.indices.reserve(kCubeFaceCount * kFaceTriangleCorners.size());
        for (const CubeFace& face : kCubeFaces) {
            const uint32_t first = static_cast<uint32_t>(mesh.vertices.size());
            for (const CubeCorner& corner : kCubeCorners) {
                mesh.vertices.push_back(Vertex3D{face.normal * kHalfSide + face.u * corner.u + face.v * corner.v, face.normal, corner.uv});
            }
            for (const uint32_t cornerIndex : kFaceTriangleCorners) {
                mesh.indices.push_back(first + cornerIndex);
            }
        }
        return mesh;
    }

    BoxMeshData MakeBox(const Vec3& size) {
        return MakeBoxParts(size, 0.0f, 0);
    }

    BoxMeshData MakeRoundedBox(const Vec3& size, float radius, uint32_t segments) {
        const float halfSmallest = std::min({size.x, size.y, size.z}) * kHalfSide;
        if (!(radius > 0.0f && halfSmallest > 0.0f)) {
            return MakeBox(size);
        }
        return MakeBoxParts(size, std::min(radius, halfSmallest), std::clamp(segments, kMinRoundedBoxSegments, kMaxRoundedBoxSegments));
    }

    MeshData MakeSphere(float radius, uint32_t segments, uint32_t rings) {
        MeshData mesh;
        if (!(radius > 0.0f)) {
            return mesh;
        }
        segments = std::clamp(segments, kMinSphereSegments, kMaxSphereDivisions);
        rings = std::clamp(rings, kMinSphereRings, kMaxSphereDivisions);
        // The vertices of the seam are there twice, with a u of 0 and of 1
        const uint32_t width = segments + 1;
        mesh.vertices.reserve(size_t{width} * (rings + 1));
        for (uint32_t ring = 0; ring <= rings; ++ring) {
            const float v = static_cast<float>(ring) / static_cast<float>(rings);
            const float fromTop = v * std::numbers::pi_v<float>;
            for (uint32_t segment = 0; segment <= segments; ++segment) {
                const float u = static_cast<float>(segment) / static_cast<float>(segments);
                const float fromFront = (2.0f * u - 1.0f) * std::numbers::pi_v<float>;
                const Vec3 normal{std::sin(fromTop) * std::sin(fromFront), std::cos(fromTop), std::sin(fromTop) * std::cos(fromFront)};
                mesh.vertices.push_back(Vertex3D{normal * radius, normal, {u, v}});
            }
        }
        for (uint32_t ring = 0; ring < rings; ++ring) {
            for (uint32_t segment = 0; segment < segments; ++segment) {
                const uint32_t upper = ring * width + segment;
                const uint32_t lower = upper + width;
                // At a pole one side of the cell is a point, so only one of its two triangles has an area
                if (ring + 1 < rings) {
                    mesh.indices.insert(mesh.indices.end(), {upper, lower, lower + 1});
                }
                if (ring > 0) {
                    mesh.indices.insert(mesh.indices.end(), {upper, lower + 1, upper + 1});
                }
            }
        }
        return mesh;
    }

    MeshData MakeEllipsoid(const Vec3& size, uint32_t segments) {
        if (!(size.x > 0.0f && size.y > 0.0f && size.z > 0.0f)) {
            return {};
        }
        const uint32_t steps = std::clamp(segments, kMinRoundedBoxSegments, kMaxRoundedBoxSegments);
        MeshData mesh = MakeSphere(kHalfSide, steps * kSphereSegmentsPerStep, steps * kSphereRingsPerStep);
        for (Vertex3D& vertex : mesh.vertices) {
            vertex.position = {vertex.position.x * size.x, vertex.position.y * size.y, vertex.position.z * size.z};
            // A normal goes by the inverse of what moved the surface
            vertex.normal = Vec3{vertex.normal.x / size.x, vertex.normal.y / size.y, vertex.normal.z / size.z}.Normalized();
        }
        return mesh;
    }

    MeshData MakePlane(const Vec2& size) {
        if (!(size.x > 0.0f && size.y > 0.0f)) {
            return {};
        }
        return MakeTopRect(size.x * kHalfSide, 0.0f, size.y * kHalfSide);
    }

}  // namespace BECore
