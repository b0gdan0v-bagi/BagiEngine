#include <BECore/Scene/SceneEllipseMesh.h>
#include <gtest/gtest.h>
#include <numbers>

namespace BECore::Tests {

    namespace {

        constexpr float kTolerance = 1e-3f;
        constexpr Vec2 kSize{100.0f, 50.0f};
        constexpr Color kFill{10, 20, 30, 200};

        [[nodiscard]] float Distance(const GeometryVertex& a, const GeometryVertex& b) {
            return std::hypot(a.x - b.x, a.y - b.y);
        }

        /// The vertices after the centre are two rings of the same length, the inner one first
        [[nodiscard]] size_t RingLength(const SceneEllipseMesh& mesh) {
            return (mesh.GetVertices().size() - 1) / 2;
        }

        void ExpectNoFoldedTriangle(const SceneEllipseMesh& mesh, float winding) {
            const Span<const GeometryVertex> vertices = mesh.GetVertices();
            const Span<const int> indices = mesh.GetIndices();
            for (size_t first = 0; first + 2 < indices.size(); first += 3) {
                const GeometryVertex& a = vertices[indices[first]];
                const GeometryVertex& b = vertices[indices[first + 1]];
                const GeometryVertex& c = vertices[indices[first + 2]];
                EXPECT_GE(winding * ((b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y)), -kTolerance) << "triangle " << first / 3;
            }
        }

    }  // namespace

    TEST(SceneEllipseMeshTest, AnyMapOfTheBoxGivesItsEllipseWithOneOutputPixelOfFeather) {
        constexpr float kPixelsPerUnit = 2.0f;
        // Moved, turned, sheared, scaled unevenly and mirrored
        const Affine2D map = Affine2D::Compose({.translation = {40.0f, -10.0f}, .radians = 0.7f, .scale = {-2.0f, 1.5f}, .shear = 0.6f});
        const Optional<Affine2D> back = map.Inverse();
        ASSERT_TRUE(back.has_value());
        SceneEllipseMesh mesh;

        mesh.Build(kSize, map, kFill, kPixelsPerUnit);

        const Span<const GeometryVertex> vertices = mesh.GetVertices();
        ASSERT_FALSE(vertices.empty());
        const size_t ring = RingLength(mesh);
        for (size_t i = 0; i < ring; ++i) {
            const GeometryVertex& inner = vertices[1 + i];
            const GeometryVertex& outer = vertices[1 + ring + i];
            // The true edge is in the middle of the ramp
            const Vec2 edge = back->TransformPoint({(inner.x + outer.x) * 0.5f, (inner.y + outer.y) * 0.5f});
            const float x = (edge.x - kSize.x * 0.5f) / (kSize.x * 0.5f);
            const float y = (edge.y - kSize.y * 0.5f) / (kSize.y * 0.5f);
            EXPECT_NEAR(x * x + y * y, 1.0f, kTolerance);
            EXPECT_NEAR(Distance(inner, outer), 1.0f / kPixelsPerUnit, kTolerance);
            EXPECT_EQ(inner.color.a, kFill.a);
            EXPECT_EQ(outer.color.a, 0);
        }
        // A mirrored map turns the triangles the other way round
        ExpectNoFoldedTriangle(mesh, -1.0f);
    }

    TEST(SceneEllipseMeshTest, TheSegmentsFollowTheSizeOnTheOutputAndTheIndicesStayInRange) {
        SceneEllipseMesh mesh;
        mesh.Build(kSize, Affine2D::Identity(), kFill, 1.0f);
        const size_t small = mesh.GetVertices().size();

        mesh.Build(kSize, Affine2D::Identity(), kFill, 4.0f);
        EXPECT_GT(mesh.GetVertices().size(), small);

        mesh.Build(kSize, Affine2D::Identity(), kFill, 1e4f);
        EXPECT_EQ(mesh.GetVertices().size(), static_cast<size_t>(SceneEllipseMesh::kMaxVertices));
        EXPECT_EQ(mesh.GetIndices().size(), static_cast<size_t>(SceneEllipseMesh::kMaxIndices));
        for (const int index : mesh.GetIndices()) {
            EXPECT_GE(index, 0);
            EXPECT_LT(index, static_cast<int>(mesh.GetVertices().size()));
        }
    }

    TEST(SceneEllipseMeshTest, AVeryThinEllipseDoesNotFoldItsInnerRing) {
        SceneEllipseMesh mesh;

        mesh.Build({200.0f, 2.0f}, Affine2D::Identity(), kFill, 1.0f);

        ASSERT_FALSE(mesh.GetIndices().empty());
        ExpectNoFoldedTriangle(mesh, 1.0f);
    }

    TEST(SceneEllipseMeshTest, ABoxOrAMapWithNoAreaLeavesNothingBehind) {
        constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
        SceneEllipseMesh mesh;
        const auto expectEmptyAfter = [&mesh](Vec2 size, const Affine2D& map, float pixelsPerUnit) {
            mesh.Build(kSize, Affine2D::Identity(), kFill, 1.0f);
            mesh.Build(size, map, kFill, pixelsPerUnit);
            EXPECT_TRUE(mesh.GetVertices().empty());
            EXPECT_TRUE(mesh.GetIndices().empty());
        };

        expectEmptyAfter({0.0f, 50.0f}, Affine2D::Identity(), 1.0f);
        expectEmptyAfter({0.0f, 0.0f}, Affine2D::Identity(), 1.0f);
        expectEmptyAfter({kNaN, 50.0f}, Affine2D::Identity(), 1.0f);
        expectEmptyAfter(kSize, Affine2D::Scale({1.0f, 0.0f}), 1.0f);
        expectEmptyAfter(kSize, Affine2D::Translation({kNaN, 0.0f}), 1.0f);
        expectEmptyAfter(kSize, Affine2D::Identity(), 0.0f);
    }

}  // namespace BECore::Tests
