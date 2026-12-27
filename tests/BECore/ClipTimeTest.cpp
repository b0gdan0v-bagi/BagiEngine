#include <BECore/Animation/ClipTime.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
        constexpr float kInfinity = std::numeric_limits<float>::infinity();
        constexpr float kDuration = 2.0f;

    }  // namespace

    TEST(ClipTimeTest, PositiveOrZeroKeepsOnlyAPositiveFiniteNumber) {
        EXPECT_EQ(PositiveOrZero(0.5f), 0.5f);
        EXPECT_EQ(PositiveOrZero(0.0f), 0.0f);
        EXPECT_EQ(PositiveOrZero(-1.0f), 0.0f);
        EXPECT_EQ(PositiveOrZero(kNaN), 0.0f);
        EXPECT_EQ(PositiveOrZero(kInfinity), 0.0f);
    }

    TEST(ClipTimeTest, ALoopWrapsAndItsEndIsItsStart) {
        EXPECT_FLOAT_EQ(LoopedClipTime(2.5, kDuration, true), 0.5f);
        EXPECT_FLOAT_EQ(LoopedClipTime(-0.5, kDuration, true), 1.5f);
        EXPECT_EQ(LoopedClipTime(kDuration, kDuration, true), 0.0f);
        // Below the end in double, the end once rounded to float
        EXPECT_EQ(LoopedClipTime(2.0 - 1e-12, kDuration, true), 0.0f);
    }

    TEST(ClipTimeTest, AOneShotHoldsItsEnds) {
        EXPECT_EQ(LoopedClipTime(-1.0, kDuration, false), 0.0f);
        EXPECT_FLOAT_EQ(LoopedClipTime(1.25, kDuration, false), 1.25f);
        EXPECT_EQ(LoopedClipTime(5.0, kDuration, false), kDuration);
    }

    TEST(ClipTimeTest, AClipWithoutAPositiveDurationIsAtItsStart) {
        for (const bool loop : {false, true}) {
            EXPECT_EQ(LoopedClipTime(1.0, 0.0f, loop), 0.0f);
            EXPECT_EQ(LoopedClipTime(1.0, -1.0f, loop), 0.0f);
            EXPECT_EQ(LoopedClipTime(1.0, kNaN, loop), 0.0f);
        }
    }

}  // namespace BECore::Tests
