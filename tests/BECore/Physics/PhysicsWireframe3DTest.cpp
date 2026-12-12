// The lines of a 3D wireframe as triangles over the picture of a camera

#include <Physics/Internal/PhysicsDebugStyle.h>
#include <Physics/Internal/PhysicsWireframe3D.h>
#include <cmath>
#include <gtest/gtest.h>
#include <numbers>

namespace BECore::Tests {

    namespace {

        constexpr Color kWhite{255, 255, 255, 255};
        /// Pixels per unit at a depth of 1 for a vertical field of 90 degrees on an output 600 high
        constexpr float kFocalPixels = 300.0f;
        constexpr float kEyeDepth = 10.0f;

        struct Box2 {
            float left = 0.0f;
            float top = 0.0f;
            float right = 0.0f;
            float bottom = 0.0f;
        };

        /// The box around the vertices, every one of which is a number
        Box2 BoundsOf(const PhysicsWireframe3D& wireframe) {
            Box2 box{1e9f, 1e9f, -1e9f, -1e9f};
            for (const GeometryVertex& vertex : wireframe.GetVertices()) {
                EXPECT_TRUE(std::isfinite(vertex.x) && std::isfinite(vertex.y)) << vertex.x << ", " << vertex.y;
                box = {eastl::min(box.left, vertex.x), eastl::min(box.top, vertex.y), eastl::max(box.right, vertex.x), eastl::max(box.bottom, vertex.y)};
            }
            return box;
        }

        /// A camera on the Z axis looking at the origin, on an output of 800 by 600
        PhysicsWireframe3D MakeWireframe(const ViewTransform& view = {}) {
            Camera3D camera;
            camera.position = {0.0f, 0.0f, kEyeDepth};
            camera.fovYRadians = std::numbers::pi_v<float> / 2.0f;
            camera.nearPlane = 1.0f;
            camera.farPlane = 50.0f;
            PhysicsWireframe3D wireframe;
            wireframe.Begin(camera, {800.0f, 600.0f}, view);
            return wireframe;
        }

    }  // namespace

    TEST(PhysicsWireframe3DTest, APointLandsWhereTheCameraShowsIt) {
        PhysicsWireframe3D wireframe = MakeWireframe();

        wireframe.AddPoint({1.0f, 2.0f, 0.0f}, 4.0f, kWhite);

        const Box2 box = BoundsOf(wireframe);
        const float x = 400.0f + kFocalPixels / kEyeDepth;
        const float y = 300.0f - 2.0f * kFocalPixels / kEyeDepth;
        EXPECT_NEAR(box.left, x - 2.0f, 0.01f);
        EXPECT_NEAR(box.right, x + 2.0f, 0.01f);
        EXPECT_NEAR(box.top, y - 2.0f, 0.01f);
        EXPECT_NEAR(box.bottom, y + 2.0f, 0.01f);
    }

    TEST(PhysicsWireframe3DTest, ALineBehindTheCameraOrBesideItsPictureAddsNothing) {
        PhysicsWireframe3D wireframe = MakeWireframe();

        wireframe.AddLine({-1.0f, 0.0f, 20.0f}, {1.0f, 0.0f, 30.0f}, kWhite);
        wireframe.AddLine({100.0f, 0.0f, 0.0f}, {100.0f, 10.0f, 0.0f}, kWhite);
        wireframe.AddPoint({0.0f, 0.0f, 20.0f}, 4.0f, kWhite);

        EXPECT_TRUE(wireframe.GetVertices().empty());
        EXPECT_TRUE(wireframe.GetIndices().empty());
    }

    TEST(PhysicsWireframe3DTest, ALineIntoTheNearPlaneIsCutThere) {
        PhysicsWireframe3D wireframe = MakeWireframe();

        // From the middle of the scene to past the eye, half a unit below the view axis
        wireframe.AddLine({0.0f, -0.5f, 0.0f}, {0.0f, -0.5f, 2.0f * kEyeDepth}, kWhite);

        const Box2 box = BoundsOf(wireframe);
        EXPECT_NEAR(box.top, 300.0f + 0.5f * kFocalPixels / kEyeDepth, kDebugLinePixels);
        EXPECT_NEAR(box.bottom, 300.0f + 0.5f * kFocalPixels, kDebugLinePixels);  // at the near plane, a depth of 1
        EXPECT_NEAR(box.left, 400.0f, kDebugLinePixels);
        EXPECT_NEAR(box.right, 400.0f, kDebugLinePixels);
    }

    TEST(PhysicsWireframe3DTest, ALineLeavingThePictureIsCutAtItsSides) {
        PhysicsWireframe3D wireframe = MakeWireframe();

        wireframe.AddLine({-1e7f, 0.0f, 0.0f}, {1e7f, 0.0f, 0.0f}, kWhite);

        const Box2 box = BoundsOf(wireframe);
        EXPECT_NEAR(box.left, 0.0f, kDebugLinePixels);
        EXPECT_NEAR(box.right, 800.0f, kDebugLinePixels);
        EXPECT_NEAR(box.bottom - box.top, kDebugLinePixels, 0.01f);
    }

    TEST(PhysicsWireframe3DTest, VerticesAreInSceneUnitsAndTheLineStaysAsWideInPixels) {
        const ViewTransform view{2.0f, 10.0f, 20.0f};
        PhysicsWireframe3D wireframe = MakeWireframe(view);

        wireframe.AddLine({-1.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, kWhite);

        const Box2 box = BoundsOf(wireframe);
        EXPECT_NEAR(box.left, view.ToViewX(400.0f - kFocalPixels / kEyeDepth), 0.01f);
        EXPECT_NEAR(box.right, view.ToViewX(400.0f + kFocalPixels / kEyeDepth), 0.01f);
        EXPECT_NEAR((box.top + box.bottom) * 0.5f, view.ToViewY(300.0f), 0.01f);
        EXPECT_NEAR((box.bottom - box.top) * view.scale, kDebugLinePixels, 0.01f);
    }

    TEST(PhysicsWireframe3DTest, ACircleFacingTheCameraIsRound) {
        PhysicsWireframe3D wireframe = MakeWireframe();

        wireframe.AddCircle({0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, 2.0f, kWhite);

        ASSERT_FALSE(wireframe.GetVertices().empty());
        for (const GeometryVertex& vertex : wireframe.GetVertices()) {
            EXPECT_NEAR(std::hypot(vertex.x - 400.0f, vertex.y - 300.0f), 2.0f * kFocalPixels / kEyeDepth, kDebugLinePixels);
        }
        const Box2 box = BoundsOf(wireframe);
        EXPECT_NEAR(box.right - box.left, box.bottom - box.top, kDebugLinePixels);
    }

}  // namespace BECore::Tests
