#include <CoreSdlGpu/SdlGpuSwapchainPolicy.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    using SdlGpuSwapchainPolicy::ChoosePresentMode;

    TEST(SdlGpuSwapchainPolicyTest, AGameWaitsForTheDisplayAndTakesMailboxWhereOffered) {
        EXPECT_EQ(ChoosePresentMode(true, true, false), SDL_GPU_PRESENTMODE_MAILBOX);
        EXPECT_EQ(ChoosePresentMode(true, false, false), SDL_GPU_PRESENTMODE_VSYNC);
    }

    TEST(SdlGpuSwapchainPolicyTest, ABenchmarkDoesNotWaitWhereItCan) {
        EXPECT_EQ(ChoosePresentMode(true, true, true), SDL_GPU_PRESENTMODE_IMMEDIATE);
        EXPECT_EQ(ChoosePresentMode(false, true, true), SDL_GPU_PRESENTMODE_MAILBOX);
        EXPECT_EQ(ChoosePresentMode(false, false, true), SDL_GPU_PRESENTMODE_VSYNC);
    }

}  // namespace BECore::Tests
