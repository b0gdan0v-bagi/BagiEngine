#include <BECore/Renderer/Render3D/MeshData.h>
#include <Common/MathTestSupport.h>
#include <algorithm>
#include <cmath>
#include <gtest/gtest.h>
#include <numbers>

namespace BECore::Tests {

    namespace {

        constexpr size_t kTriangleCorners = 3;
        constexpr float kTolerance = 1e-5f;
        constexpr Vec3 kSize{4.0f, 1.0f, 2.0f};
        constexpr float kRadius = 0.25f;
        constexpr uint32_t kSegments = 3;
        constexpr Vec3 kUp{0.0f, 1.0f, 0.0f};
        constexpr float kSphereRadius = 2.0f;
        constexpr uint32_t kSphereSegments = 32;
        constexpr uint32_t kSphereRings = 16;

        struct Bounds {
            Vec3 min{INFINITY, INFINITY, INFINITY};
            Vec3 max{-INFINITY, -INFINITY, -INFINITY};

            void Add(const MeshData& mesh) {
                for (const Vertex3D& vertex : mesh.vertices) {
                    min = {std::min(min.x, vertex.position.x), std::min(min.y, vertex.position.y), std::min(min.z, vertex.position.z)};
                    max = {std::max(max.x, vertex.position.x), std::max(max.y, vertex.position.y), std::max(max.z, vertex.position.z)};
                }
            }
        };

        Bounds BoundsOf(const BoxMeshData& box) {
            Bounds bounds;
            bounds.Add(box.body);
            bounds.Add(box.face);
            return bounds;
        }

        void ExpectBounds(const BoxMeshData& box, const Vec3& size) {
            const Bounds bounds = BoundsOf(box);
            ExpectVecNear(bounds.max, size * 0.5f);
            ExpectVecNear(bounds.min, size * -0.5f);
        }

        /// Front faces are counter-clockwise: each triangle's own normal points to the side every one of its vertex normals does
        void ExpectSound(const MeshData& mesh) {
            ASSERT_EQ(mesh.indices.size() % kTriangleCorners, 0u);
            for (const Vertex3D& vertex : mesh.vertices) {
                EXPECT_NEAR(vertex.normal.Length(), 1.0f, kTolerance);
            }
            for (size_t i = 0; i < mesh.indices.size(); i += kTriangleCorners) {
                ASSERT_LT(mesh.indices[i], mesh.vertices.size());
                ASSERT_LT(mesh.indices[i + 1], mesh.vertices.size());
                ASSERT_LT(mesh.indices[i + 2], mesh.vertices.size());
                const Vertex3D& a = mesh.vertices[mesh.indices[i]];
                const Vertex3D& b = mesh.vertices[mesh.indices[i + 1]];
                const Vertex3D& c = mesh.vertices[mesh.indices[i + 2]];
                const Vec3 turned = Cross(b.position - a.position, c.position - a.position);
                ASSERT_GT(turned.Length(), 0.0f) << "a degenerate triangle at index " << i;
                for (const Vertex3D* vertex : {&a, &b, &c}) {
                    ASSERT_GT(Dot(turned.Normalized(), vertex->normal), 0.0f) << "triangle at index " << i;
                }
            }
        }

        /// A closed surface of outward triangles encloses its volume; a hole or a side turned inside out changes the sum
        float EnclosedVolume(const BoxMeshData& box) {
            float volume = 0.0f;
            for (const MeshData* mesh : {&box.body, &box.face}) {
                for (size_t i = 0; i < mesh->indices.size(); i += kTriangleCorners) {
                    const Vec3 a = mesh->vertices[mesh->indices[i]].position;
                    const Vec3 b = mesh->vertices[mesh->indices[i + 1]].position;
                    const Vec3 c = mesh->vertices[mesh->indices[i + 2]].position;
                    volume += Dot(a, Cross(b, c)) / 6.0f;
                }
            }
            return volume;
        }

        /// The face is one flat rectangle at the top, facing up, with the texture square on it: u along +X, v along +Z
        void ExpectTopRect(const MeshData& face, float halfWidth, float height, float halfDepth) {
            ASSERT_EQ(face.indices.size(), 6u);
            Bounds bounds;
            bounds.Add(face);
            ExpectVecNear(bounds.min, {-halfWidth, height, -halfDepth});
            ExpectVecNear(bounds.max, {halfWidth, height, halfDepth});
            for (const Vertex3D& vertex : face.vertices) {
                EXPECT_EQ(vertex.normal, kUp);
                EXPECT_FLOAT_EQ(vertex.uv.x, vertex.position.x > 0.0f ? 1.0f : 0.0f);
                EXPECT_FLOAT_EQ(vertex.uv.y, vertex.position.z > 0.0f ? 1.0f : 0.0f);
            }
        }

    }  // namespace

    TEST(MeshShapesTest, BoxIsASharpBoxOfItsSize) {
        const BoxMeshData box = MakeBox(kSize);
        ExpectSound(box.body);
        ExpectSound(box.face);
        ExpectBounds(box, kSize);
        EXPECT_NEAR(EnclosedVolume(box), kSize.x * kSize.y * kSize.z, kTolerance);
        ExpectTopRect(box.face, 2.0f, 0.5f, 1.0f);
        // Sharp: five sides of two triangles, each flat
        EXPECT_EQ(box.body.indices.size(), 5u * 6u);
    }

    TEST(MeshShapesTest, UprightSidesOfABoxKeepTheTextureUpright) {
        for (const Vertex3D& vertex : MakeBox(kSize).body.vertices) {
            if (vertex.normal.y == 0.0f) {
                EXPECT_FLOAT_EQ(vertex.uv.y, vertex.position.y > 0.0f ? 0.0f : 1.0f);
            }
        }
    }

    TEST(MeshShapesTest, RoundedBoxIsClosedAndKeepsItsSize) {
        const BoxMeshData box = MakeRoundedBox(kSize, kRadius, kSegments);
        ExpectSound(box.body);
        ExpectSound(box.face);
        ExpectBounds(box, kSize);
        // The rounding takes away less than a square prism of the radius along each of the twelve edges
        const float edges = 4.0f * (kSize.x + kSize.y + kSize.z);
        EXPECT_LT(EnclosedVolume(box), kSize.x * kSize.y * kSize.z);
        EXPECT_GT(EnclosedVolume(box), kSize.x * kSize.y * kSize.z - edges * kRadius * kRadius);
    }

    TEST(MeshShapesTest, RoundingIsCircular) {
        const BoxMeshData box = MakeRoundedBox(kSize, kRadius, kSegments);
        const Vec3 inner = kSize * 0.5f - Vec3{kRadius, kRadius, kRadius};
        for (const Vertex3D& vertex : box.body.vertices) {
            const Vec3 center{std::clamp(vertex.position.x, -inner.x, inner.x), std::clamp(vertex.position.y, -inner.y, inner.y), std::clamp(vertex.position.z, -inner.z, inner.z)};
            const Vec3 fromCenter = vertex.position - center;
            EXPECT_NEAR(fromCenter.Length(), kRadius, kTolerance);
            ExpectVecNear(fromCenter.Normalized(), vertex.normal, 1e-4f);
        }
    }

    TEST(MeshShapesTest, FaceIsTheFlatPartOfTheTop) {
        ExpectTopRect(MakeRoundedBox(kSize, kRadius, kSegments).face, 2.0f - kRadius, 0.5f, 1.0f - kRadius);
    }

    TEST(MeshShapesTest, ZeroOrNegativeRadiusIsThePlainBox) {
        const BoxMeshData sharp = MakeBox(kSize);
        for (const float radius : {0.0f, -1.0f}) {
            const BoxMeshData box = MakeRoundedBox(kSize, radius, kSegments);
            EXPECT_EQ(box.body.indices, sharp.body.indices);
            EXPECT_EQ(box.body.vertices.size(), sharp.body.vertices.size());
            EXPECT_EQ(box.face.vertices.size(), sharp.face.vertices.size());
        }
    }

    TEST(MeshShapesTest, OversizedRadiusStopsAtHalfTheSmallestSide) {
        // Half the smallest side is 0.5: the sides across Y are rounded all the way, the others keep a flat part
        const BoxMeshData box = MakeRoundedBox(kSize, 100.0f, kSegments);
        ExpectSound(box.body);
        ExpectSound(box.face);
        ExpectBounds(box, kSize);
        ExpectTopRect(box.face, 1.5f, 0.5f, 0.5f);
    }

    TEST(MeshShapesTest, FullyRoundedCubeHasNoFace) {
        const BoxMeshData ball = MakeRoundedBox({2.0f, 2.0f, 2.0f}, 1.0f, kSegments);
        EXPECT_TRUE(ball.face.vertices.empty());
        EXPECT_TRUE(ball.face.indices.empty());
        ExpectSound(ball.body);
        for (const Vertex3D& vertex : ball.body.vertices) {
            EXPECT_NEAR(vertex.position.Length(), 1.0f, kTolerance);
        }
    }

    TEST(MeshShapesTest, SegmentsAreClampedToTheRange) {
        EXPECT_EQ(MakeRoundedBox(kSize, kRadius, 0).body.indices.size(), MakeRoundedBox(kSize, kRadius, kMinRoundedBoxSegments).body.indices.size());
        EXPECT_EQ(MakeRoundedBox(kSize, kRadius, 1000).body.indices.size(), MakeRoundedBox(kSize, kRadius, kMaxRoundedBoxSegments).body.indices.size());
        EXPECT_LT(MakeRoundedBox(kSize, kRadius, 2).body.indices.size(), MakeRoundedBox(kSize, kRadius, 3).body.indices.size());
        ExpectSound(MakeRoundedBox(kSize, kRadius, kMaxRoundedBoxSegments).body);
    }

    TEST(MeshShapesTest, PlaneLiesInXzAndFacesUp) {
        const MeshData plane = MakePlane({6.0f, 4.0f});
        ExpectSound(plane);
        ExpectTopRect(plane, 3.0f, 0.0f, 2.0f);
    }

    TEST(MeshShapesTest, SphereIsAClosedSurfaceOfOutwardTriangles) {
        const MeshData sphere = MakeSphere(kSphereRadius, kSphereSegments, kSphereRings);
        ExpectSound(sphere);
        for (const Vertex3D& vertex : sphere.vertices) {
            ExpectVecNear(vertex.position, vertex.normal * kSphereRadius);
        }
        Bounds bounds;
        bounds.Add(sphere);
        ExpectVecNear(bounds.max, {kSphereRadius, kSphereRadius, kSphereRadius});
        ExpectVecNear(bounds.min, {-kSphereRadius, -kSphereRadius, -kSphereRadius});
        const float volume = 4.0f / 3.0f * std::numbers::pi_v<float> * kSphereRadius * kSphereRadius * kSphereRadius;
        EXPECT_LT(EnclosedVolume({sphere, {}}), volume);
        EXPECT_GT(EnclosedVolume({sphere, {}}), volume * 0.95f);
    }

    TEST(MeshShapesTest, ATextureGoesOnceAroundASphereFromPoleToPole) {
        const MeshData sphere = MakeSphere(kSphereRadius, kSphereSegments, kSphereRings);
        size_t seam = 0;
        for (const Vertex3D& vertex : sphere.vertices) {
            EXPECT_GE(vertex.uv.x, 0.0f);
            EXPECT_LE(vertex.uv.x, 1.0f);
            EXPECT_GE(vertex.uv.y, 0.0f);
            EXPECT_LE(vertex.uv.y, 1.0f);
            if (vertex.uv.y == 0.0f) {
                ExpectVecNear(vertex.position, {0.0f, kSphereRadius, 0.0f});
            }
            if (vertex.uv.y == 1.0f) {
                ExpectVecNear(vertex.position, {0.0f, -kSphereRadius, 0.0f});
            }
            // The middle of the texture faces +Z, with u growing to the right of who looks at it from there
            if (vertex.uv.x == 0.5f) {
                EXPECT_NEAR(vertex.position.x, 0.0f, kTolerance);
                EXPECT_GE(vertex.position.z, -kTolerance);
            }
            if (vertex.uv.x == 0.75f) {
                EXPECT_GE(vertex.position.x, -kTolerance);
            }
            if (vertex.uv.x == 0.0f) {
                ++seam;
                EXPECT_TRUE(std::any_of(sphere.vertices.begin(), sphere.vertices.end(),
                                        [&vertex](const Vertex3D& other) { return other.uv.x == 1.0f && other.uv.y == vertex.uv.y && (other.position - vertex.position).Length() < kTolerance; }));
            }
        }
        EXPECT_EQ(seam, kSphereRings + 1);
    }

    TEST(MeshShapesTest, SphereDivisionsAreClampedToTheRange) {
        const MeshData smallest = MakeSphere(kSphereRadius, 0, 0);
        ExpectSound(smallest);
        EXPECT_EQ(smallest.indices, MakeSphere(kSphereRadius, kMinSphereSegments, kMinSphereRings).indices);
        EXPECT_EQ(MakeSphere(kSphereRadius, 100000, kMinSphereRings).indices.size(), MakeSphere(kSphereRadius, kMaxSphereDivisions, kMinSphereRings).indices.size());
    }

    TEST(MeshShapesTest, AnEllipsoidFillsItsSizeAndItsNormalsStandOnItsSurface) {
        const MeshData mesh = MakeEllipsoid(kSize, kSegments);
        ExpectSound(mesh);
        ExpectBounds({mesh, {}}, kSize);
        const Vec3 half = kSize * 0.5f;
        for (const Vertex3D& vertex : mesh.vertices) {
            const Vec3 at = vertex.position;
            EXPECT_NEAR(Vec3(at.x / half.x, at.y / half.y, at.z / half.z).Length(), 1.0f, kTolerance);
            ExpectVecNear(vertex.normal, Vec3{at.x / (half.x * half.x), at.y / (half.y * half.y), at.z / (half.z * half.z)}.Normalized(), 1e-4f);
        }
    }

    TEST(MeshShapesTest, AnEllipsoidIsAsRoundAsABallMadeOfARoundedBox) {
        // A quarter turn of a rounded edge is two halves of kSegments steps
        const uint32_t around = 4 * 2 * kSegments;
        EXPECT_EQ(MakeEllipsoid(kSize, kSegments).indices, MakeSphere(1.0f, around, around / 2).indices);
        EXPECT_EQ(MakeEllipsoid(kSize, 0).indices, MakeEllipsoid(kSize, kMinRoundedBoxSegments).indices);
        EXPECT_EQ(MakeEllipsoid(kSize, 1000).indices.size(), MakeEllipsoid(kSize, kMaxRoundedBoxSegments).indices.size());
    }

    TEST(MeshShapesTest, SizeThatIsNotPositiveGivesNothing) {
        for (const Vec3& size : {Vec3{0.0f, 1.0f, 1.0f}, Vec3{1.0f, -1.0f, 1.0f}, Vec3{1.0f, 1.0f, NAN}}) {
            for (const BoxMeshData& box : {MakeBox(size), MakeRoundedBox(size, kRadius, kSegments)}) {
                EXPECT_TRUE(box.body.vertices.empty());
                EXPECT_TRUE(box.face.vertices.empty());
            }
            EXPECT_TRUE(MakeEllipsoid(size, kSegments).vertices.empty());
        }
        EXPECT_TRUE(MakePlane({1.0f, 0.0f}).vertices.empty());
        EXPECT_TRUE(MakePlane({-1.0f, 1.0f}).vertices.empty());
        for (const float radius : {0.0f, -1.0f, NAN}) {
            EXPECT_TRUE(MakeSphere(radius, kSphereSegments, kSphereRings).vertices.empty());
        }
    }

}  // namespace BECore::Tests
