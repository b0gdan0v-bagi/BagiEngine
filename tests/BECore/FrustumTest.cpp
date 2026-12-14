#include <BECore/Math/Frustum.h>
#include <BECore/Renderer/Render3D/Camera3D.h>
#include <gtest/gtest.h>
#include <limits>
#include <numbers>

namespace BECore::Tests {

    namespace {

        constexpr float kNear = 1.0f;
        constexpr float kFar = 10.0f;

        /// At the origin, looking down -Z with a quarter turn of view both ways: at a depth d it sees from -d to d
        Frustum Perspective() {
            Camera3D camera;
            camera.position = {};
            camera.target = {0.0f, 0.0f, -1.0f};
            camera.fovYRadians = std::numbers::pi_v<float> * 0.5f;
            camera.nearPlane = kNear;
            camera.farPlane = kFar;
            return Frustum::FromViewProjection(camera.ProjectionMatrix(1.0f) * camera.ViewMatrix());
        }

        /// Looking down -Z: x from -2 to 2, y from -1 to 1, depth from kNear to kFar
        Frustum Orthographic() {
            return Frustum::FromViewProjection(Mat4::Orthographic(-2.0f, 2.0f, -1.0f, 1.0f, kNear, kFar));
        }

        Aabb Cube(const Vec3& center, float half = 0.25f) {
            return {center - Vec3{half, half, half}, center + Vec3{half, half, half}};
        }

    }  // namespace

    TEST(FrustumTest, ABoxOutsideOneOfTheSixPlanesIsOutAndOneThatCrossesItIsNot) {
        struct Plane {
            Vec3 inside;
            Vec3 on;
            Vec3 outside;
        };
        // Left, right, bottom, top, near, far, at a depth of 5
        const Array<Plane, 6> planes{{
            {{-4.0f, 0.0f, -5.0f}, {-5.0f, 0.0f, -5.0f}, {-6.0f, 0.0f, -5.0f}},
            {{4.0f, 0.0f, -5.0f}, {5.0f, 0.0f, -5.0f}, {6.0f, 0.0f, -5.0f}},
            {{0.0f, -4.0f, -5.0f}, {0.0f, -5.0f, -5.0f}, {0.0f, -6.0f, -5.0f}},
            {{0.0f, 4.0f, -5.0f}, {0.0f, 5.0f, -5.0f}, {0.0f, 6.0f, -5.0f}},
            {{0.0f, 0.0f, -1.5f}, {0.0f, 0.0f, -kNear}, {0.0f, 0.0f, -0.5f}},
            {{0.0f, 0.0f, -9.0f}, {0.0f, 0.0f, -kFar}, {0.0f, 0.0f, -11.0f}},
        }};
        const Frustum frustum = Perspective();
        for (size_t i = 0; i < planes.size(); ++i) {
            EXPECT_TRUE(frustum.Intersects(Cube(planes[i].inside))) << i;
            EXPECT_TRUE(frustum.Intersects(Cube(planes[i].on))) << i;
            EXPECT_FALSE(frustum.Intersects(Cube(planes[i].outside))) << i;
        }
    }

    TEST(FrustumTest, ASphereIsOutOnlyWhenTheWholeOfItIsPastAPlane) {
        // At a depth of 5 the right plane is at x = 5, and its normal leans at 45 degrees: the plane is 2 / sqrt(2) from x = 7
        const Frustum frustum = Perspective();
        EXPECT_TRUE(frustum.Intersects(Vec3{7.0f, 0.0f, -5.0f}, 1.5f));
        EXPECT_FALSE(frustum.Intersects(Vec3{7.0f, 0.0f, -5.0f}, 1.3f));
        EXPECT_TRUE(frustum.Intersects(Vec3{0.0f, 0.0f, 1.0f}, 2.5f));
        EXPECT_FALSE(frustum.Intersects(Vec3{0.0f, 0.0f, 1.0f}, 1.5f));
    }

    TEST(FrustumTest, TheNearPlaneIsAtDepthZeroOfTheClipVolume) {
        // Between the camera and the near plane: a test that took the depth from -w to w would keep it
        EXPECT_FALSE(Perspective().Intersects({{-0.1f, -0.1f, -0.8f}, {0.1f, 0.1f, -0.6f}}));
        EXPECT_FALSE(Orthographic().Intersects({{-0.1f, -0.1f, -0.8f}, {0.1f, 0.1f, -0.6f}}));
    }

    TEST(FrustumTest, ABoxAroundTheWholeVolumeIsIn) {
        EXPECT_TRUE(Perspective().Intersects(Cube({}, 100.0f)));
        EXPECT_TRUE(Orthographic().Intersects(Cube({}, 100.0f)));
    }

    TEST(FrustumTest, ABoxBehindTheCameraIsOut) {
        EXPECT_FALSE(Perspective().Intersects(Cube({0.0f, 0.0f, 5.0f})));
    }

    TEST(FrustumTest, AnOrthographicVolumeDoesNotWidenWithTheDepth) {
        const Frustum frustum = Orthographic();
        for (const float depth : {2.0f, 9.0f}) {
            EXPECT_TRUE(frustum.Intersects(Cube({1.5f, 0.5f, -depth}))) << depth;
            EXPECT_FALSE(frustum.Intersects(Cube({2.5f, 0.0f, -depth}))) << depth;
            EXPECT_FALSE(frustum.Intersects(Cube({0.0f, -1.5f, -depth}))) << depth;
        }
    }

    TEST(FrustumTest, ABoxThatIsNotANumberIsKept) {
        const float nan = std::numeric_limits<float>::quiet_NaN();
        const Aabb far = Cube({100.0f, 0.0f, -5.0f});
        for (Aabb box : {Aabb{{nan, far.min.y, far.min.z}, far.max}, Aabb{far.min, {far.max.x, nan, far.max.z}}}) {
            EXPECT_TRUE(Perspective().Intersects(box));
        }
    }

}  // namespace BECore::Tests
