#include <BECore/Math/Affine2D.h>
#include <Common/Require.h>
#include <gtest/gtest.h>
#include <limits>
#include <numbers>

namespace BECore::Tests {

    static_assert(Affine2D{}.IsTranslation());
    static_assert((Affine2D::Translation({3.0f, 4.0f}) * Affine2D::Identity()).TransformPoint({1.0f, 1.0f}) == Vec2{4.0f, 5.0f});

    namespace {

        constexpr float kQuarterTurn = std::numbers::pi_v<float> * 0.5f;
        constexpr float kTolerance = 1e-4f;

        void ExpectNear(Vec2 actual, Vec2 expected) {
            EXPECT_NEAR(actual.x, expected.x, kTolerance);
            EXPECT_NEAR(actual.y, expected.y, kTolerance);
        }

    }  // namespace

    TEST(Affine2DTest, CompileTimeChecks) {}

    TEST(Affine2DTest, APositiveTurnTakesPlusXTowardPlusY) {
        const Affine2D turn = Affine2D::RotationAbout({}, kQuarterTurn);

        ExpectNear(turn.TransformPoint({1.0f, 0.0f}), {0.0f, 1.0f});
        ExpectNear(turn.TransformPoint({0.0f, 1.0f}), {-1.0f, 0.0f});
    }

    TEST(Affine2DTest, ATurnAboutAPointLeavesThatPoint) {
        const Affine2D turn = Affine2D::RotationAbout({10.0f, 20.0f}, kQuarterTurn);

        ExpectNear(turn.TransformPoint({10.0f, 20.0f}), {10.0f, 20.0f});
        ExpectNear(turn.TransformPoint({15.0f, 20.0f}), {10.0f, 25.0f});
    }

    TEST(Affine2DTest, AProductAppliesItsRightSideFirst) {
        const Affine2D move = Affine2D::Translation({10.0f, 0.0f});
        const Affine2D turn = Affine2D::RotationAbout({}, kQuarterTurn);

        ExpectNear((move * turn).TransformPoint({1.0f, 0.0f}), {10.0f, 1.0f});
        ExpectNear((turn * move).TransformPoint({1.0f, 0.0f}), {0.0f, 11.0f});
    }

    TEST(Affine2DTest, TheInverseTakesAPointBack) {
        const Affine2D map = Affine2D::Translation({40.0f, -7.0f}) * Affine2D::RotationAbout({3.0f, 5.0f}, 0.7f);
        const Vec2 point{12.0f, 34.0f};

        const Affine2D inverse = Require(map.Inverse());

        ExpectNear(inverse.TransformPoint(map.TransformPoint(point)), point);
    }

    TEST(Affine2DTest, AMapThatFlattensThePlaneHasNoInverse) {
        EXPECT_FALSE((Affine2D{{0.0f, 0.0f}, {0.0f, 1.0f}, {}}).Inverse().has_value());
        EXPECT_FALSE((Affine2D{{1.0f, 2.0f}, {2.0f, 4.0f}, {}}).Inverse().has_value());
        EXPECT_FALSE(Affine2D::RotationAbout({}, std::numeric_limits<float>::quiet_NaN()).Inverse().has_value());
        // Small is not flat: the test is against the lengths of the axes
        EXPECT_TRUE((Affine2D{{0.001f, 0.0f}, {0.0f, 0.001f}, {}}).Inverse().has_value());
    }

}  // namespace BECore::Tests
