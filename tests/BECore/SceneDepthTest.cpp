#include <BECore/Math/Mat4.h>
#include <BECore/Math/Vec4.h>
#include <BECore/Renderer/Render3D/SceneDepth.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr float kNear = 0.5f;
        constexpr float kFar = 50.0f;
        constexpr float kFovY = 1.0f;
        constexpr float kAspect = 1.6f;
        constexpr float kTilt = 0.6f;           ///< radians
        constexpr float kPlaneDistance = 5.0f;  ///< along the view, to where the plane crosses the camera's axis
        constexpr Vec2 kTexel{1.0f / 160.0f, 1.0f / 100.0f};
        constexpr Vec2 kInside{0.3f, 0.7f};  ///< off both axes of the picture, so that the perspective counts

        SceneDepth Camera() {
            return SceneDepth{nullptr, kNear, kFar, std::tan(kFovY * 0.5f), kAspect};
        }

        /// Where the camera's matrix puts a point of view space: uv and stored depth
        struct Projected {
            Vec2 uv;
            float depth = 0.0f;
        };

        Projected Project(const Vec3& point) {
            const Vec4 clip = Mat4::Perspective(kFovY, kAspect, kNear, kFar) * Vec4(point, 1.0f);
            return {Vec2{0.5f + 0.5f * clip.x / clip.w, 0.5f - 0.5f * clip.y / clip.w}, clip.z / clip.w};
        }

        /// The stored depth at @p uv of the plane through (0, 0, -kPlaneDistance) with the normal @p normal
        float PlaneDepth(const Vec2& uv, const Vec3& normal) {
            const SceneDepth camera = Camera();
            const Vec3 ray{(uv.x * 2.0f - 1.0f) * camera.tanHalfFovY * camera.aspect, (1.0f - uv.y * 2.0f) * camera.tanHalfFovY, -1.0f};
            const float along = Dot(Vec3{0.0f, 0.0f, -kPlaneDistance}, normal) / Dot(ray, normal);
            return Project(ray * along).depth;
        }

        SceneDepthNeighbourhood Plane(const Vec2& uv, const Vec3& normal) {
            return {PlaneDepth(uv, normal), PlaneDepth({uv.x - kTexel.x, uv.y}, normal), PlaneDepth({uv.x + kTexel.x, uv.y}, normal), PlaneDepth({uv.x, uv.y - kTexel.y}, normal),
                    PlaneDepth({uv.x, uv.y + kTexel.y}, normal)};
        }

        /// Turned about X: the top of the plane leans away from the camera
        Vec3 TiltedAboutX() {
            return {0.0f, std::sin(kTilt), std::cos(kTilt)};
        }

        /// Turned about Y: the normal leans to the left
        Vec3 TiltedAboutY() {
            return {-std::sin(kTilt), 0.0f, std::cos(kTilt)};
        }

        void ExpectNear(const Vec3& actual, const Vec3& expected, float tolerance) {
            EXPECT_NEAR(actual.x, expected.x, tolerance);
            EXPECT_NEAR(actual.y, expected.y, tolerance);
            EXPECT_NEAR(actual.z, expected.z, tolerance);
        }

        constexpr float kNormalTolerance = 2e-3f;

    }  // namespace

    TEST(SceneDepthTest, WhatTheCameraMatrixWritesComesBackAsThePointItIsOf) {
        for (const Vec3 point : {Vec3{0.0f, 0.0f, -kNear}, Vec3{1.5f, -0.75f, -3.0f}, Vec3{-6.0f, 4.0f, -20.0f}}) {
            const Projected projected = Project(point);
            const float tolerance = 1e-3f * -point.z;

            EXPECT_NEAR(LinearViewDepth(projected.depth, Camera()), -point.z, tolerance);
            ExpectNear(ViewPosition(projected.uv, projected.depth, Camera()), point, tolerance);
        }
        EXPECT_NEAR(LinearViewDepth(1.0f, Camera()), kFar, 1e-3f * kFar);
    }

    TEST(SceneDepthTest, ThePlaneTurnedAboutEitherAxisGivesItsNormalTowardsTheCamera) {
        for (const Vec3 normal : {Vec3{0.0f, 0.0f, 1.0f}, TiltedAboutX(), TiltedAboutY()}) {
            ExpectNear(ViewNormal(kInside, kTexel, Plane(kInside, normal), Camera()), normal, kNormalTolerance);
        }
    }

    // The neighbour across the silhouette is nearer to the camera than the plane, so only the difference to the centre tells it apart
    TEST(SceneDepthTest, ANeighbourOnAnotherSurfaceOrOnTheBackgroundIsNotTaken) {
        SceneDepthNeighbourhood silhouette = Plane(kInside, TiltedAboutY());
        silhouette.left = Project({0.0f, 0.0f, -1.0f}).depth;
        silhouette.up = 1.0f;
        ExpectNear(ViewNormal(kInside, kTexel, silhouette, Camera()), TiltedAboutY(), kNormalTolerance);

        SceneDepthNeighbourhood mirrored = Plane(kInside, TiltedAboutX());
        mirrored.right = 1.0f;
        mirrored.down = Project({0.0f, 0.0f, -1.0f}).depth;
        ExpectNear(ViewNormal(kInside, kTexel, mirrored, Camera()), TiltedAboutX(), kNormalTolerance);
    }

    // A sampler that clamps to the edge gives the texel itself for a neighbour off the picture
    TEST(SceneDepthTest, ATexelOnThePictureBorderTakesTheNeighbourThatIsOnThePicture) {
        const Vec2 topLeft{0.5f * kTexel.x, 0.5f * kTexel.y};
        const Vec2 bottomRight{1.0f - 0.5f * kTexel.x, 1.0f - 0.5f * kTexel.y};
        for (const Vec3 normal : {TiltedAboutX(), TiltedAboutY()}) {
            SceneDepthNeighbourhood first = Plane(topLeft, normal);
            first.left = first.center;
            first.up = first.center;
            ExpectNear(ViewNormal(topLeft, kTexel, first, Camera()), normal, kNormalTolerance);

            SceneDepthNeighbourhood last = Plane(bottomRight, normal);
            last.right = last.center;
            last.down = last.center;
            ExpectNear(ViewNormal(bottomRight, kTexel, last, Camera()), normal, kNormalTolerance);
        }
    }

    TEST(SceneDepthTest, ATexelWithNoNeighbourAlongAnAxisFacesTheCamera) {
        const SceneDepthNeighbourhood plane = Plane(kInside, TiltedAboutX());
        const SceneDepthNeighbourhood column{plane.center, 1.0f, 1.0f, plane.up, plane.down};

        EXPECT_EQ(ViewNormal(kInside, kTexel, column, Camera()), (Vec3{0.0f, 0.0f, 1.0f}));
    }

}  // namespace BECore::Tests
