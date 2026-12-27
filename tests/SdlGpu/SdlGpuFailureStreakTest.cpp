#include <CoreSdlGpu/SdlGpuFailureStreak.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    TEST(SdlGpuFailureStreakTest, ADeviceThatKeepsFailingIsSaidOnce) {
        SdlGpuFailureStreak streak;
        streak.BeginFrame();
        EXPECT_TRUE(streak.Fail());
        EXPECT_FALSE(streak.Fail()) << "another call of the same frame";
        streak.BeginFrame();
        EXPECT_FALSE(streak.Fail());
    }

    TEST(SdlGpuFailureStreakTest, AFailureAfterAGoodFrameIsSaidAgain) {
        SdlGpuFailureStreak streak;
        streak.BeginFrame();
        EXPECT_TRUE(streak.Fail());
        streak.BeginFrame();
        streak.Submit();
        streak.BeginFrame();
        EXPECT_TRUE(streak.Fail());
    }

    // A pass that fails in every frame is submitted all the same: the submit must not let it be said in every frame
    TEST(SdlGpuFailureStreakTest, ASubmitOfAFrameWithAFailureKeepsTheStreak) {
        SdlGpuFailureStreak streak;
        streak.BeginFrame();
        EXPECT_TRUE(streak.Fail());
        streak.Submit();
        streak.BeginFrame();
        EXPECT_FALSE(streak.Fail());
    }

}  // namespace BECore::Tests
