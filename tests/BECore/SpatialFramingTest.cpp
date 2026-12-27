#include <BECore/Math/Mat4.h>
#include <BECore/Scene/Spatial/SpatialFraming.h>
#include <Common/Printers.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    TEST(SpatialFramingTest, EveryViewHoldsAllOfTheBoundsInsideItsFrustum) {
        FramingBounds bounds;
        bounds.Add({3.0f, -1.0f, 2.0f});
        bounds.Add({4.0f, 7.0f, 2.5f});  // tall and thin, off the origin
        constexpr float kFov = 0.9f;

        for (const FramingView view : {FramingView::Corner, FramingView::Front, FramingView::Back, FramingView::Left, FramingView::Right, FramingView::Top}) {
            for (const float aspect : {0.4f, 2.5f}) {
                const Camera3D camera = FrameBounds(bounds, FramingDirection(view), kFov, aspect, 1.0f);
                const Mat4 toView = camera.ViewMatrix();
                for (int corner = 0; corner < 8; ++corner) {
                    const Vec3 point{(corner & 1) != 0 ? bounds.max.x : bounds.min.x, (corner & 2) != 0 ? bounds.max.y : bounds.min.y, (corner & 4) != 0 ? bounds.max.z : bounds.min.z};
                    const Vec3 seen = toView.TransformPoint(point);
                    const float depth = -seen.z;
                    const float halfHeight = depth * std::tan(kFov * 0.5f);
                    EXPECT_GT(depth, camera.nearPlane) << static_cast<int>(view) << ' ' << aspect;
                    EXPECT_LT(depth, camera.farPlane);
                    EXPECT_LE(std::abs(seen.y), halfHeight) << static_cast<int>(view) << ' ' << aspect;
                    EXPECT_LE(std::abs(seen.x), halfHeight * aspect) << static_cast<int>(view) << ' ' << aspect;
                }
            }
        }
    }

    TEST(SpatialFramingTest, APointIsStillSeenFromADistanceAndTheFarPlaneKeepsWhatWasAsked) {
        FramingBounds bounds;
        bounds.Add({1.0f, 1.0f, 1.0f});

        const Camera3D camera = FrameBounds(bounds, FramingDirection(FramingView::Front), 1.0f, 1.0f, 500.0f);

        EXPECT_GT((camera.position - camera.target).Length(), 0.0f);
        EXPECT_GT(camera.nearPlane, 0.0f);
        EXPECT_EQ(camera.farPlane, 500.0f);
    }

}  // namespace BECore::Tests
