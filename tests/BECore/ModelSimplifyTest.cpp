// The mesh simplifier: fewer triangles over the same vertices, with the outline, the seams and the joints kept

#include <BECore/Model/ModelSimplify.h>
#include <BECore/Renderer/Render3D/MeshData.h>
#include <cmath>
#include <gtest/gtest.h>
#include <numbers>

namespace BECore::Tests {

    namespace {

        struct Mesh {
            Vector<Vec3> positions;
            Vector<Vec3> normals;
            Vector<Vec2> uvs;
            Vector<ModelSkinInfluence> influences;
            Vector<uint32_t> indices;

            uint32_t Add(const Vec3& position, const Vec3& normal, const Vec2& uv) {
                positions.push_back(position);
                normals.push_back(normal);
                uvs.push_back(uv);
                return static_cast<uint32_t>(positions.size() - 1);
            }

            void Quad(uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
                for (const uint32_t index : {a, b, c, a, c, d}) {
                    indices.push_back(index);
                }
            }

            [[nodiscard]] ModelMeshView View() const {
                return {positions, normals, uvs, influences, indices};
            }
        };

        size_t Triangles(const Vector<uint32_t>& indices) {
            return indices.size() / 3;
        }

        /// Twice the area along the normal of the @p triangle -th triangle of @p indices
        Vec3 Facing(const Mesh& mesh, const Vector<uint32_t>& indices, size_t triangle) {
            const Vec3 a = mesh.positions[indices[3 * triangle]];
            return Cross(mesh.positions[indices[3 * triangle + 1]] - a, mesh.positions[indices[3 * triangle + 2]] - a);
        }

        Vec3 Centroid(const Mesh& mesh, const Vector<uint32_t>& indices, size_t triangle) {
            return (mesh.positions[indices[3 * triangle]] + mesh.positions[indices[3 * triangle + 1]] + mesh.positions[indices[3 * triangle + 2]]) / 3.0f;
        }

        float Area(const Mesh& mesh, const Vector<uint32_t>& indices) {
            float area = 0.0f;
            for (size_t i = 0; i < Triangles(indices); ++i) {
                area += Facing(mesh, indices, i).Length() * 0.5f;
            }
            return area;
        }

        /// The square 0..1 of the XZ plane facing +Y, in @p cells by @p cells quads over the columns @p first to @p end
        void AddGrid(Mesh& mesh, int cells, int first, int end, float uOffset) {
            const uint32_t start = static_cast<uint32_t>(mesh.positions.size());
            const int columns = end - first + 1;
            for (int row = 0; row <= cells; ++row) {
                for (int column = first; column <= end; ++column) {
                    const float x = static_cast<float>(column) / static_cast<float>(cells);
                    const float z = static_cast<float>(row) / static_cast<float>(cells);
                    mesh.Add({x, 0.0f, z}, {0.0f, 1.0f, 0.0f}, {x + uOffset, z});
                }
            }
            for (int row = 0; row < cells; ++row) {
                for (int column = 0; column < columns - 1; ++column) {
                    const uint32_t corner = start + static_cast<uint32_t>(row * columns + column);
                    const uint32_t below = corner + static_cast<uint32_t>(columns);
                    mesh.Quad(corner, below, below + 1, corner + 1);
                }
            }
        }

        Mesh Sphere() {
            const MeshData data = MakeSphere(1.0f, 32, 16);
            Mesh mesh;
            for (const Vertex3D& vertex : data.vertices) {
                mesh.Add(vertex.position, vertex.normal, vertex.uv);
            }
            mesh.indices = data.indices;
            return mesh;
        }

        /// An open cylinder around Y whose triangles share no vertex and have the normal of their face
        Mesh FacetedCylinder(int segments, int rings) {
            Mesh mesh;
            const auto at = [segments, rings](int segment, int ring) {
                const float angle = 2.0f * std::numbers::pi_v<float> * static_cast<float>(segment % segments) / static_cast<float>(segments);
                return Vec3{std::cos(angle), static_cast<float>(ring) / static_cast<float>(rings), -std::sin(angle)};
            };
            const auto triangle = [&mesh](const Vec3& a, const Vec3& b, const Vec3& c) {
                const Vec3 normal = Cross(b - a, c - a).Normalized();
                for (const Vec3& point : {a, b, c}) {
                    mesh.indices.push_back(mesh.Add(point, normal, {}));
                }
            };
            for (int ring = 0; ring < rings; ++ring) {
                for (int segment = 0; segment < segments; ++segment) {
                    triangle(at(segment, ring), at(segment + 1, ring), at(segment + 1, ring + 1));
                    triangle(at(segment, ring), at(segment + 1, ring + 1), at(segment, ring + 1));
                }
            }
            return mesh;
        }

    }  // namespace

    TEST(ModelSimplifyTest, APlaneReachesTheTargetAndKeepsItsOutline) {
        Mesh mesh;
        AddGrid(mesh, 10, 0, 10, 0.0f);

        const Vector<uint32_t> result = SimplifyModelMesh(mesh.View(), 20);

        ASSERT_FALSE(result.empty());
        EXPECT_LE(Triangles(result), 20u);
        // A flat square covered once: a lost corner or a fold would change the area
        EXPECT_NEAR(Area(mesh, result), 1.0f, 1e-4f);
        for (size_t i = 0; i < Triangles(result); ++i) {
            EXPECT_GT(Facing(mesh, result, i).y, 0.0f) << "triangle " << i;
        }
    }

    TEST(ModelSimplifyTest, ASphereReachesTheTargetWithoutAFlippedFace) {
        const Mesh mesh = Sphere();
        const size_t target = Triangles(mesh.indices) / 4;

        const Vector<uint32_t> result = SimplifyModelMesh(mesh.View(), target);

        EXPECT_LE(Triangles(result), target);
        EXPECT_GE(Triangles(result), target - 4);
        float highest = 0.0f;
        float widest = 0.0f;
        for (size_t i = 0; i < Triangles(result); ++i) {
            EXPECT_GT(Dot(Facing(mesh, result, i), Centroid(mesh, result, i)), 0.0f) << "triangle " << i;
            highest = std::max(highest, mesh.positions[result[3 * i]].y);
            widest = std::max(widest, std::abs(mesh.positions[result[3 * i]].x));
        }
        EXPECT_GT(highest, 0.9f);
        EXPECT_GT(widest, 0.9f);
    }

    TEST(ModelSimplifyTest, AUvSeamKeepsEachSideItsOwnCoordinates) {
        // Two islands that meet in the middle of the plane: the right one has other coordinates
        constexpr float kRightIsland = 2.0f;
        Mesh mesh;
        AddGrid(mesh, 10, 0, 5, 0.0f);
        AddGrid(mesh, 10, 5, 10, kRightIsland);

        const Vector<uint32_t> result = SimplifyModelMesh(mesh.View(), 30);

        EXPECT_LE(Triangles(result), 30u);
        EXPECT_NEAR(Area(mesh, result), 1.0f, 1e-4f);
        for (size_t i = 0; i < Triangles(result); ++i) {
            const bool isRight = Centroid(mesh, result, i).x > 0.5f;
            for (size_t corner = 0; corner < 3; ++corner) {
                const uint32_t vertex = result[3 * i + corner];
                EXPECT_EQ(mesh.uvs[vertex].x >= kRightIsland, isRight) << "triangle " << i;
            }
        }
    }

    TEST(ModelSimplifyTest, AFacetedMeshSimplifies) {
        const Mesh mesh = FacetedCylinder(32, 8);
        const size_t target = Triangles(mesh.indices) / 4;

        const Vector<uint32_t> result = SimplifyModelMesh(mesh.View(), target);

        EXPECT_LE(Triangles(result), target);
        float lowest = 1.0f;
        float highest = 0.0f;
        for (size_t i = 0; i < Triangles(result); ++i) {
            const Vec3 middle = Centroid(mesh, result, i);
            EXPECT_GT(Dot(Facing(mesh, result, i), Vec3{middle.x, 0.0f, middle.z}), 0.0f) << "triangle " << i;
            for (size_t corner = 0; corner < 3; ++corner) {
                const float y = mesh.positions[result[3 * i + corner]].y;
                lowest = std::min(lowest, y);
                highest = std::max(highest, y);
            }
        }
        EXPECT_EQ(lowest, 0.0f);
        EXPECT_EQ(highest, 1.0f);
    }

    TEST(ModelSimplifyTest, AVertexGoesOntoOneOfItsOwnJointBeforeANearerOne) {
        // A flat square around a vertex beside its first corner, which another joint moves, as the opposite one
        Mesh mesh;
        uint32_t joint = 1;
        for (const Vec3& point : {Vec3{0.0f, 0.0f, 0.0f}, Vec3{1.0f, 0.0f, 0.0f}, Vec3{1.0f, 0.0f, -1.0f}, Vec3{0.0f, 0.0f, -1.0f}, Vec3{0.1f, 0.0f, -0.1f}}) {
            mesh.Add(point, {0.0f, 1.0f, 0.0f}, {});
            ModelSkinInfluence influence;
            influence.joints[0] = static_cast<uint8_t>(joint);
            influence.weights[0] = 1.0f;
            mesh.influences.push_back(influence);
            joint = 1 - joint;
        }
        mesh.influences.back().joints[0] = 0;
        mesh.indices = {4, 0, 1, 4, 1, 2, 4, 2, 3, 4, 3, 0};

        const Vector<uint32_t> result = SimplifyModelMesh(mesh.View(), 2);

        // The middle vertex went onto a corner of joint 0, so both triangles meet on the diagonal between those two
        ASSERT_EQ(Triangles(result), 2u);
        for (const uint32_t corner : {1u, 3u}) {
            EXPECT_EQ(std::count(result.begin(), result.end(), corner), 2) << "corner " << corner;
        }
    }

    TEST(ModelSimplifyTest, TheSameMeshGivesTheSameAnswer) {
        const Mesh mesh = Sphere();

        EXPECT_EQ(SimplifyModelMesh(mesh.View(), 100), SimplifyModelMesh(mesh.View(), 100));
    }

    TEST(ModelSimplifyTest, ATargetOutOfReachLeavesAClosedShape) {
        Mesh mesh;
        for (const Vec3& point : {Vec3{0.0f, 0.0f, 0.0f}, Vec3{1.0f, 0.0f, 0.0f}, Vec3{0.0f, 1.0f, 0.0f}, Vec3{0.0f, 0.0f, 1.0f}}) {
            mesh.Add(point, {}, {});
        }
        // A tetrahedron, then a triangle with two corners at one place
        mesh.indices = {0, 2, 1, 0, 1, 3, 0, 3, 2, 1, 2, 3, 0, 1, 1};

        EXPECT_EQ(Triangles(SimplifyModelMesh(mesh.View(), 1)), 4u);
    }

    TEST(ModelSimplifyTest, AVertexWithMoreTrianglesThanTheCapStays) {
        constexpr uint32_t kRim = 500;
        Mesh mesh;
        const uint32_t hub = mesh.Add({}, {0.0f, 1.0f, 0.0f}, {});
        for (uint32_t i = 0; i < kRim; ++i) {
            const float angle = 2.0f * std::numbers::pi_v<float> * static_cast<float>(i) / kRim;
            mesh.Add({std::cos(angle), 0.0f, -std::sin(angle)}, {0.0f, 1.0f, 0.0f}, {});
        }
        for (uint32_t i = 0; i < kRim; ++i) {
            for (const uint32_t index : {hub, 1 + i, 1 + (i + 1) % kRim}) {
                mesh.indices.push_back(index);
            }
        }

        const Vector<uint32_t> result = SimplifyModelMesh(mesh.View(), 10);

        for (size_t i = 0; i < Triangles(result); ++i) {
            EXPECT_GT(Facing(mesh, result, i).y, 0.0f) << "triangle " << i;
        }
        EXPECT_NE(std::find(result.begin(), result.end(), hub), result.end());
    }

}  // namespace BECore::Tests
