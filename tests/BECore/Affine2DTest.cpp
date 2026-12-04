#include <BECore/Math/Affine2D.h>
#include <Common/Require.h>
#include <cmath>
#include <gtest/gtest.h>
#include <limits>
#include <numbers>

namespace BECore::Tests {

    static_assert(Affine2D{}.IsTranslation());
    static_assert((Affine2D::Translation({3.0f, 4.0f}) * Affine2D::Identity()).TransformPoint({1.0f, 1.0f}) == Vec2{4.0f, 5.0f});
    static_assert(Affine2D::ScaleAbout({10.0f, 20.0f}, {2.0f, -3.0f}).TransformPoint({10.0f, 20.0f}) == Vec2{10.0f, 20.0f});
    static_assert(Affine2D::ScaleAbout({10.0f, 20.0f}, {2.0f, -3.0f}).TransformPoint({11.0f, 21.0f}) == Vec2{12.0f, 17.0f});

    namespace {

        constexpr float kQuarterTurn = std::numbers::pi_v<float> * 0.5f;
        constexpr float kTolerance = 1e-4f;

        void ExpectNear(Vec2 actual, Vec2 expected) {
            EXPECT_NEAR(actual.x, expected.x, kTolerance);
            EXPECT_NEAR(actual.y, expected.y, kTolerance);
        }

        void ExpectNear(const Affine2D& actual, const Affine2D& expected) {
            ExpectNear(actual.axisX, expected.axisX);
            ExpectNear(actual.axisY, expected.axisY);
            ExpectNear(actual.origin, expected.origin);
        }

        void ExpectNear(const Affine2D::Parts& actual, const Affine2D::Parts& expected) {
            ExpectNear(actual.translation, expected.translation);
            EXPECT_NEAR(actual.radians, expected.radians, kTolerance);
            ExpectNear(actual.scale, expected.scale);
            EXPECT_NEAR(actual.shear, expected.shear, kTolerance);
        }

        void ExpectExactly(const Affine2D::Parts& actual, const Affine2D::Parts& expected) {
            EXPECT_EQ(actual.translation.x, expected.translation.x);
            EXPECT_EQ(actual.translation.y, expected.translation.y);
            EXPECT_EQ(actual.radians, expected.radians);
            EXPECT_EQ(actual.scale.x, expected.scale.x);
            EXPECT_EQ(actual.scale.y, expected.scale.y);
            EXPECT_EQ(actual.shear, expected.shear);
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

    TEST(Affine2DTest, ComposedPartsScaleThenShearThenTurnThenMove) {
        const Affine2D map = Affine2D::Compose({.translation = {10.0f, 20.0f}, .radians = kQuarterTurn, .scale = {2.0f, 3.0f}, .shear = 0.5f});

        // (1, 1) is scaled to (2, 3), sheared to (3.5, 3), turned to (-3, 3.5)
        ExpectNear(map.TransformPoint({1.0f, 1.0f}), {7.0f, 23.5f});
    }

    TEST(Affine2DTest, PartsWithAPositiveXScaleComeBackAsTheyWere) {
        for (const float radians : {0.0f, 0.4f, kQuarterTurn, 2.5f, -0.4f, -kQuarterTurn, -2.5f}) {
            for (const float scaleY : {0.5f, -3.0f}) {
                for (const float shear : {0.0f, 0.6f, -1.2f}) {
                    SCOPED_TRACE(testing::Message() << "radians " << radians << ", y scale " << scaleY << ", shear " << shear);
                    const Affine2D::Parts parts{.translation = {-7.0f, 12.0f}, .radians = radians, .scale = {2.0f, scaleY}, .shear = shear};
                    const Affine2D map = Affine2D::Compose(parts);

                    const Affine2D::Parts apart = Require(map.Decompose());

                    ExpectNear(apart, parts);
                    ExpectNear(Affine2D::Compose(apart), map);
                }
            }
        }
    }

    TEST(Affine2DTest, ANegativeXScaleComesBackAsAHalfTurnWithTheOtherYScale) {
        constexpr float kHalfTurn = std::numbers::pi_v<float>;
        for (const float scaleY : {3.0f, -3.0f}) {
            SCOPED_TRACE(testing::Message() << "y scale " << scaleY);
            const Affine2D map = Affine2D::Compose({.translation = {1.0f, 2.0f}, .radians = 0.3f, .scale = {-2.0f, scaleY}, .shear = 0.4f});

            const Affine2D::Parts apart = Require(map.Decompose());

            ExpectNear(apart, {.translation = {1.0f, 2.0f}, .radians = 0.3f - kHalfTurn, .scale = {2.0f, -scaleY}, .shear = 0.4f});
            ExpectNear(Affine2D::Compose(apart), map);
        }
    }

    TEST(Affine2DTest, AnUnevenScaleOverATurnIsATurnAScaleAndAShear) {
        const Affine2D map = Affine2D::Scale({2.0f, 1.0f}) * Affine2D::RotationAbout({}, kQuarterTurn * 0.5f);

        const Affine2D::Parts apart = Require(map.Decompose());

        ExpectNear(apart, {.radians = std::atan(0.5f), .scale = {std::sqrt(2.5f), 2.0f / std::sqrt(2.5f)}, .shear = -0.75f});
        ExpectNear(Affine2D::Compose(apart), map);
    }

    TEST(Affine2DTest, AMapWithoutTurnAndShearTakesApartExactly) {
        ExpectExactly(Require(Affine2D::Identity().Decompose()), {});
        ExpectExactly(Require(Affine2D::Translation({3.7f, -11.1f}).Decompose()), {.translation = {3.7f, -11.1f}});
        // In float 0.7 * 0.9 / 0.7 is not 0.9, so a y scale taken from the determinant shows here
        for (const float scaleY : {0.9f, -0.9f}) {
            const Affine2D::Parts parts{.translation = {0.1f, 0.2f}, .scale = {0.7f, scaleY}};
            const Affine2D map = Affine2D::Compose(parts);

            EXPECT_EQ(map.axisX, (Vec2{0.7f, 0.0f}));
            EXPECT_EQ(map.axisY, (Vec2{0.0f, scaleY}));
            ExpectExactly(Require(map.Decompose()), parts);
        }
    }

    TEST(Affine2DTest, TheInverseTakesAPointBack) {
        const Affine2D map = Affine2D::Translation({40.0f, -7.0f}) * Affine2D::RotationAbout({3.0f, 5.0f}, 0.7f);
        const Vec2 point{12.0f, 34.0f};

        const Affine2D inverse = Require(map.Inverse());

        ExpectNear(inverse.TransformPoint(map.TransformPoint(point)), point);
    }

    TEST(Affine2DTest, AMapThatFlattensThePlaneHasNoInverseAndNoParts) {
        for (const Affine2D& flat : {Affine2D{{0.0f, 0.0f}, {0.0f, 1.0f}, {}}, Affine2D{{1.0f, 2.0f}, {2.0f, 4.0f}, {}}, Affine2D::Scale({1.0f, 0.0f}),
                                     Affine2D::RotationAbout({}, std::numeric_limits<float>::quiet_NaN())}) {
            SCOPED_TRACE(testing::Message() << "axes (" << flat.axisX.x << ", " << flat.axisX.y << ") (" << flat.axisY.x << ", " << flat.axisY.y << ")");
            EXPECT_FALSE(flat.Inverse().has_value());
            EXPECT_FALSE(flat.Decompose().has_value());
        }
        // Small is not flat: the test is against the lengths of the axes
        const Affine2D small = Affine2D::Scale({0.001f, 0.001f});
        EXPECT_TRUE(small.Inverse().has_value());
        EXPECT_TRUE(small.Decompose().has_value());
    }

}  // namespace BECore::Tests
