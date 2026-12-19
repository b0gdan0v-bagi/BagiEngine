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
        Mat4 PerspectiveViewProjection() {
            Camera3D camera;
            camera.position = {};
            camera.target = {0.0f, 0.0f, -1.0f};
            camera.fovYRadians = std::numbers::pi_v<float> * 0.5f;
            camera.nearPlane = kNear;
            camera.farPlane = kFar;
            return camera.ProjectionMatrix(1.0f) * camera.ViewMatrix();
        }

        Frustum Perspective() {
            return Frustum::FromViewProjection(PerspectiveViewProjection());
        }

        /// A box looking down -Z from the origin, from depth 0 to @p depth
        Frustum Box(float left, float right, float depth) {
            return Frustum::FromViewProjection(Mat4::Orthographic(left, right, -11.0f, 11.0f, 0.0f, depth));
        }

        /// Looking down -Z: x from -2 to 2, y from -1 to 1, depth from kNear to kFar
        Frustum Orthographic() {
            return Frustum::FromViewProjection(Mat4::Orthographic(-2.0f, 2.0f, -1.0f, 1.0f, kNear, kFar));
        }

        Aabb Cube(const Vec3& center, float half = 0.25f) {
            return {center - Vec3{half, half, half}, center + Vec3{half, half, half}};
        }

        constexpr uint32_t kEveryLane = (1u << AabbBlock::kLanes) - 1u;

        /// Cubes of several sizes inside, outside and across every plane of both volumes above
        Vector<Aabb> SpreadOfCubes() {
            const Array<float, 7> aside{-12.0f, -5.0f, -2.0f, 0.0f, 1.0f, 4.0f, 12.0f};
            const Array<float, 7> along{-12.0f, -10.0f, -5.0f, -1.5f, -1.0f, -0.5f, 3.0f};
            const Array<float, 3> halves{0.25f, 0.5f, 1.5f};
            Vector<Aabb> cubes;
            for (const float x : aside) {
                for (const float y : aside) {
                    for (const float z : along) {
                        cubes.push_back(Cube({x, y, z}, halves[cubes.size() % halves.size()]));
                    }
                }
            }
            return cubes;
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

    TEST(FrustumTest, AVolumeContainsAnotherOnlyWithEveryCornerOfItInside) {
        // What Perspective() keeps reaches 10 to each side at its far plane, at a depth of kFar
        const Mat4 view = PerspectiveViewProjection();
        EXPECT_TRUE(Box(-11.0f, 11.0f, 11.0f).Contains(view));
        EXPECT_FALSE(Box(-11.0f, 9.0f, 11.0f).Contains(view)) << "a corner is cut off";
        EXPECT_FALSE(Box(-11.0f, 11.0f, 9.0f).Contains(view)) << "the far plane is past the box";
        EXPECT_FALSE(Box(-11.0f, 11.0f, 11.0f).Contains(Mat4::Scale({1.0f, 0.0f, 1.0f}))) << "no inverse";
        EXPECT_FALSE(Box(-11.0f, 11.0f, 11.0f).Contains(Mat4::Translation({std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f})));
    }

    TEST(FrustumTest, ABoxMovedAsCenterAndHalfSizeIsTheBoxAroundItsMovedCorners) {
        const Mat4 turned = Mat4::Translation({1.0f, -2.0f, 3.0f}) * Mat4::RotationY(0.7f) * Mat4::Scale({2.0f, 0.5f, 1.5f});
        for (const Aabb& box : SpreadOfCubes()) {
            const Vec3 first = turned.TransformPoint(box.min);
            Aabb around{first, first};
            for (uint32_t corner = 0; corner < 8; ++corner) {
                const Vec3 point = turned.TransformPoint({(corner & 1u) != 0 ? box.max.x : box.min.x, (corner & 2u) != 0 ? box.max.y : box.min.y, (corner & 4u) != 0 ? box.max.z : box.min.z});
                around.Extend(point);
            }
            const CenterExtents byCenter = TransformCenterExtents(turned, CenterExtentsOf(box));
            const Vec3 low = byCenter.center - byCenter.half;
            const Vec3 high = byCenter.center + byCenter.half;
            EXPECT_NEAR(low.x, around.min.x, 1e-3f);
            EXPECT_NEAR(low.y, around.min.y, 1e-3f);
            EXPECT_NEAR(low.z, around.min.z, 1e-3f);
            EXPECT_NEAR(high.x, around.max.x, 1e-3f);
            EXPECT_NEAR(high.y, around.max.y, 1e-3f);
            EXPECT_NEAR(high.z, around.max.z, 1e-3f);
        }
    }

    TEST(FrustumTest, ABoxIsContainedOnlyWhenEveryCornerOfItIsInsideEveryPlane) {
        const Frustum frustum = Orthographic();
        EXPECT_TRUE(frustum.Contains(Cube({0.0f, 0.0f, -5.0f})));
        // The sides touch the planes of x and y from inside
        EXPECT_TRUE(frustum.Contains({{-2.0f, -1.0f, -5.0f}, {2.0f, 1.0f, -2.0f}}));
        EXPECT_FALSE(frustum.Contains({{-2.0f, -1.0f, -5.0f}, {2.01f, 1.0f, -2.0f}})) << "one corner is out";
        EXPECT_FALSE(frustum.Contains({{-2.0f, -1.0f, -5.0f}, {2.0f, 1.0f, -0.5f}})) << "it reaches the camera side of the near plane";
        EXPECT_FALSE(frustum.Contains(Cube({0.0f, 0.0f, -5.0f}, 100.0f))) << "a box around the volume is not inside it";
        EXPECT_FALSE(frustum.Contains(Cube({0.0f, 0.0f, 5.0f})));

        // What Contains() holds, Intersects() keeps
        for (const Aabb& box : SpreadOfCubes()) {
            for (const Frustum& volume : {Perspective(), frustum}) {
                if (volume.Contains(box)) {
                    EXPECT_TRUE(volume.Intersects(box));
                }
            }
        }
    }

    TEST(FrustumTest, ABoxThatIsNotANumberOrNotFiniteIsNotContained) {
        constexpr float kNan = std::numeric_limits<float>::quiet_NaN();
        constexpr float kInfinity = std::numeric_limits<float>::infinity();
        const Aabb inside = Cube({0.0f, 0.0f, -5.0f});
        for (const Frustum& frustum : {Perspective(), Orthographic()}) {
            EXPECT_FALSE(frustum.Contains({{kNan, inside.min.y, inside.min.z}, inside.max}));
            EXPECT_FALSE(frustum.Contains({inside.min, {inside.max.x, inside.max.y, kNan}}));
            EXPECT_FALSE(frustum.Contains({inside.min, {kInfinity, inside.max.y, inside.max.z}}));
            EXPECT_FALSE(frustum.Contains({{-kInfinity, -kInfinity, -kInfinity}, {kInfinity, kInfinity, kInfinity}}));
        }
    }

    TEST(FrustumTest, ABoxThatIsNotANumberIsKept) {
        const float nan = std::numeric_limits<float>::quiet_NaN();
        const Aabb far = Cube({100.0f, 0.0f, -5.0f});
        for (Aabb box : {Aabb{{nan, far.min.y, far.min.z}, far.max}, Aabb{far.min, {far.max.x, nan, far.max.z}}}) {
            EXPECT_TRUE(Perspective().Intersects(box));
        }
    }

    TEST(FrustumTest, ABlockAnswersEachLaneAsTheBoxAlone) {
        const Vector<Aabb> cubes = SpreadOfCubes();
        for (const Frustum& frustum : {Perspective(), Orthographic()}) {
            size_t kept = 0;
            for (size_t first = 0; first + AabbBlock::kLanes <= cubes.size(); first += AabbBlock::kLanes) {
                AabbBlock block;
                for (size_t lane = 0; lane < AabbBlock::kLanes; ++lane) {
                    block.Set(lane, TransformCenterExtents(Mat4::Identity(), cubes[first + lane]));
                }
                const uint32_t answer = frustum.IntersectsEach(block);
                EXPECT_EQ(answer & ~kEveryLane, 0u);
                for (size_t lane = 0; lane < AabbBlock::kLanes; ++lane) {
                    const bool alone = frustum.Intersects(cubes[first + lane]);
                    EXPECT_EQ((answer >> lane) & 1u, alone ? 1u : 0u) << "cube " << first + lane;
                    kept += alone ? 1 : 0;
                }
            }
            EXPECT_GT(kept, 0u);
            EXPECT_LT(kept, cubes.size());
        }
    }

    TEST(FrustumTest, ALaneThatIsNotANumberIsKeptAndItsNeighboursAreNot) {
        const float nan = std::numeric_limits<float>::quiet_NaN();
        const CenterExtents outside = TransformCenterExtents(Mat4::Identity(), Cube({100.0f, 0.0f, -5.0f}));
        for (size_t unknown = 0; unknown < AabbBlock::kLanes; ++unknown) {
            AabbBlock block;
            for (size_t lane = 0; lane < AabbBlock::kLanes; ++lane) {
                block.Set(lane, outside);
            }
            block.Set(unknown, {{nan, nan, nan}, {}});
            EXPECT_EQ(Perspective().IntersectsEach(block), 1u << unknown);
            EXPECT_EQ(Orthographic().IntersectsEach(block), 1u << unknown);
        }
    }

}  // namespace BECore::Tests
