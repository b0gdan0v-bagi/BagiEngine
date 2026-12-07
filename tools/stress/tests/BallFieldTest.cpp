#include <Stress/BallField.h>
#include <Stress/StressSettings.h>
#include <cmath>
#include <gtest/gtest.h>

namespace BECore::Stress::Tests {

    namespace {

        constexpr FieldView kView{1920.0f, 1080.0f};
        constexpr uint32_t kCounts[] = {0, 1, 100, 163, 2000, 20000, kMaxCount};

        /// The whole of ball @p index is inside the box
        void ExpectInside(const BallField& field, uint32_t index) {
            const Rect& box = field.GetBox();
            const Vec2 place = field.PlaceOf(index);
            EXPECT_GE(place.x - field.GetRadius(), box.x) << index;
            EXPECT_LE(place.x + field.GetRadius(), box.x + box.w) << index;
            EXPECT_GE(place.y - field.GetRadius(), box.y) << index;
            EXPECT_LE(place.y + field.GetRadius(), box.y + box.h) << index;
        }

    }  // namespace

    TEST(BallFieldTest, MoreBallsAreSmallerAndHaveTheSameRadiusInMetres) {
        float previous = kMaxBallRadius;
        for (const uint32_t count : kCounts) {
            const BallField field(count, kView);
            EXPECT_LE(field.GetRadius(), previous) << count;
            EXPECT_GT(field.GetRadius(), 0.0f) << count;
            EXPECT_FLOAT_EQ(field.GetRadius() / field.GetUnitsPerMeter(), kBallRadiusMetres) << count;
            previous = field.GetRadius();
        }
        EXPECT_EQ(BallField(1, kView).GetRadius(), kMaxBallRadius);
        EXPECT_LT(BallField(2000, kView).GetRadius(), kMaxBallRadius);
        // The scale stays one that the physics world takes as it is
        EXPECT_GT(BallField(kMaxCount, kView).GetUnitsPerMeter(), 1.0f);
        EXPECT_LT(BallField(0, kView).GetUnitsPerMeter(), 1000.0f);
    }

    TEST(BallFieldTest, EveryBallIsLaidInsideTheBoxWithoutTouchingTheOneBeside) {
        for (const uint32_t count : kCounts) {
            SCOPED_TRACE(count);
            const BallField field(count, kView);
            const uint32_t step = count > 20000 ? 997 : 1;
            for (uint32_t i = 0; i < count; i += step) {
                ExpectInside(field, i);
            }
            if (count > 1) {
                ExpectInside(field, count - 1);
                const Vec2 beside = field.PlaceOf(1) - field.PlaceOf(0);
                EXPECT_GT(std::hypot(beside.x, beside.y), 2.0f * field.GetRadius());
            }
        }
    }

    TEST(BallFieldTest, TheShakeIsAClosedPathThatLeavesNoStepLongerThanABall) {
        constexpr float kRadius = 10.0f;
        Vec2 previous = ShakeOffset(0, kRadius);
        EXPECT_EQ(previous.x, 0.0f);
        EXPECT_EQ(previous.y, 0.0f);
        for (uint32_t step = 1; step <= kShakePeriodSteps; ++step) {
            const Vec2 offset = ShakeOffset(step, kRadius);
            EXPECT_LT(std::hypot(offset.x - previous.x, offset.y - previous.y), kRadius) << step;
            EXPECT_EQ(offset.x, ShakeOffset(step + 1000 * kShakePeriodSteps, kRadius).x) << step;
            EXPECT_EQ(offset.y, ShakeOffset(step + 1000 * kShakePeriodSteps, kRadius).y) << step;
            previous = offset;
        }
    }

    TEST(BallFieldTest, ABallIsADiscInItsTexture) {
        const Vector<uint8_t> pixels = MakeBallPixels(kBallTextureSide);
        ASSERT_EQ(pixels.size(), static_cast<size_t>(kBallTextureSide) * kBallTextureSide * 4);
        const auto alphaAt = [&pixels](uint32_t x, uint32_t y) { return pixels[(static_cast<size_t>(y) * kBallTextureSide + x) * 4 + 3]; };
        EXPECT_EQ(alphaAt(0, 0), 0);
        EXPECT_EQ(alphaAt(kBallTextureSide / 2, kBallTextureSide / 2), 255);
    }

}  // namespace BECore::Stress::Tests
