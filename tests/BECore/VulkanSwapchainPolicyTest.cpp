#include <CoreVulkan/VulkanSwapchainPolicy.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    using namespace VulkanSwapchainPolicy;

    namespace {

        constexpr uint32_t kUnset = std::numeric_limits<uint32_t>::max();

        VkSurfaceCapabilitiesKHR MakeCaps(VkExtent2D current, VkExtent2D minExtent, VkExtent2D maxExtent) {
            VkSurfaceCapabilitiesKHR caps{};
            caps.currentExtent = current;
            caps.minImageExtent = minExtent;
            caps.maxImageExtent = maxExtent;
            return caps;
        }

        VkSurfaceFormatKHR Format(VkFormat format, VkColorSpaceKHR space = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            return VkSurfaceFormatKHR{format, space};
        }

    }  // namespace

    TEST(VulkanSwapchainPolicyTest, ClassifyResultMapsTheResultsOfAcquireAndPresent) {
        static_assert(ClassifyResult(VK_SUCCESS) == SwapchainStatus::Ok);
        EXPECT_EQ(ClassifyResult(VK_SUCCESS), SwapchainStatus::Ok);
        EXPECT_EQ(ClassifyResult(VK_SUBOPTIMAL_KHR), SwapchainStatus::Suboptimal);
        EXPECT_EQ(ClassifyResult(VK_ERROR_OUT_OF_DATE_KHR), SwapchainStatus::OutOfDate);
        EXPECT_EQ(ClassifyResult(VK_ERROR_SURFACE_LOST_KHR), SwapchainStatus::SurfaceLost);
        EXPECT_EQ(ClassifyResult(VK_ERROR_DEVICE_LOST), SwapchainStatus::DeviceLost);
        EXPECT_EQ(ClassifyResult(VK_ERROR_OUT_OF_HOST_MEMORY), SwapchainStatus::Failed);
        EXPECT_EQ(ClassifyResult(VK_NOT_READY), SwapchainStatus::Failed);
    }

    TEST(VulkanSwapchainPolicyTest, ActionAfterAcquire) {
        static_assert(ActionAfter(SwapchainStage::Acquire, SwapchainStatus::Ok) == SwapchainAction::Proceed);
        EXPECT_EQ(ActionAfter(SwapchainStage::Acquire, SwapchainStatus::Ok), SwapchainAction::Proceed);
        // Suboptimal signaled the semaphore: the frame goes on and is submitted
        EXPECT_EQ(ActionAfter(SwapchainStage::Acquire, SwapchainStatus::Suboptimal), SwapchainAction::ProceedAndRecreateLater);
        // Out of date signaled nothing: rebuild now and acquire again
        EXPECT_EQ(ActionAfter(SwapchainStage::Acquire, SwapchainStatus::OutOfDate), SwapchainAction::RecreateAndRetry);
        EXPECT_EQ(ActionAfter(SwapchainStage::Acquire, SwapchainStatus::Failed), SwapchainAction::Fail);
    }

    TEST(VulkanSwapchainPolicyTest, ActionAfterPresentNeverRetries) {
        EXPECT_EQ(ActionAfter(SwapchainStage::Present, SwapchainStatus::Ok), SwapchainAction::Proceed);
        // The frame is already submitted: the swapchain is rebuilt before the next one
        EXPECT_EQ(ActionAfter(SwapchainStage::Present, SwapchainStatus::Suboptimal), SwapchainAction::ProceedAndRecreateLater);
        EXPECT_EQ(ActionAfter(SwapchainStage::Present, SwapchainStatus::OutOfDate), SwapchainAction::ProceedAndRecreateLater);
        EXPECT_EQ(ActionAfter(SwapchainStage::Present, SwapchainStatus::Failed), SwapchainAction::Fail);
    }

    TEST(VulkanSwapchainPolicyTest, AFailedPresentRebuildsAndAFailedAcquireDoesNot) {
        static_assert(MarksSwapchainDirty(SwapchainStage::Present, SwapchainAction::Fail));
        EXPECT_TRUE(MarksSwapchainDirty(SwapchainStage::Present, ActionAfter(SwapchainStage::Present, ClassifyResult(VK_ERROR_OUT_OF_DEVICE_MEMORY))));
        EXPECT_FALSE(MarksSwapchainDirty(SwapchainStage::Acquire, ActionAfter(SwapchainStage::Acquire, ClassifyResult(VK_ERROR_OUT_OF_DEVICE_MEMORY))));
    }

    TEST(VulkanSwapchainPolicyTest, ALostSurfaceIsRemadeAndALostDeviceEndsDrawingAtBothStages) {
        for (const SwapchainStage stage : {SwapchainStage::Acquire, SwapchainStage::Present}) {
            EXPECT_EQ(ActionAfter(stage, SwapchainStatus::SurfaceLost), SwapchainAction::RemakeSurface);
            EXPECT_EQ(ActionAfter(stage, SwapchainStatus::DeviceLost), SwapchainAction::DeviceLost);
        }
    }

    TEST(VulkanSwapchainPolicyTest, ARecreateTellsALostSurfaceFromOtherFailedQueries) {
        static_assert(RecreateFailureOf(VK_ERROR_SURFACE_LOST_KHR) == SwapchainRecreateResult::SurfaceLost);
        EXPECT_EQ(RecreateFailureOf(VK_ERROR_SURFACE_LOST_KHR), SwapchainRecreateResult::SurfaceLost);
        EXPECT_EQ(RecreateFailureOf(VK_ERROR_OUT_OF_HOST_MEMORY), SwapchainRecreateResult::Failed);
    }

    TEST(VulkanSwapchainPolicyTest, TheExtentOfAMinimizedSurfaceIsZero) {
        // A minimized Win32 surface fixes its extent at 0 x 0, whatever size was asked for
        EXPECT_TRUE(IsZeroExtent(ChooseExtent(MakeCaps({0, 0}, {0, 0}, {0, 0}), 1920, 1080)));
        EXPECT_TRUE(IsZeroExtent({0, 600}));
        EXPECT_TRUE(IsZeroExtent({800, 0}));
        EXPECT_FALSE(IsZeroExtent({1, 1}));
    }

    TEST(VulkanSwapchainPolicyTest, PresentModeNameNamesTheModesAndAnythingElseIsOther) {
        static_assert(PresentModeName(VK_PRESENT_MODE_FIFO_KHR) == "FIFO");
        EXPECT_EQ(PresentModeName(VK_PRESENT_MODE_FIFO_KHR), "FIFO");
        EXPECT_EQ(PresentModeName(VK_PRESENT_MODE_MAILBOX_KHR), "MAILBOX");
        EXPECT_EQ(PresentModeName(VK_PRESENT_MODE_IMMEDIATE_KHR), "IMMEDIATE");
        EXPECT_EQ(PresentModeName(VK_PRESENT_MODE_FIFO_RELAXED_KHR), "FIFO_RELAXED");
        EXPECT_EQ(PresentModeName(VK_PRESENT_MODE_SHARED_DEMAND_REFRESH_KHR), "other");
    }

    TEST(VulkanSwapchainPolicyTest, ChoosePresentModeUncappedTakesImmediate) {
        const VkPresentModeKHR modes[] = {VK_PRESENT_MODE_FIFO_KHR, VK_PRESENT_MODE_IMMEDIATE_KHR, VK_PRESENT_MODE_MAILBOX_KHR};
        EXPECT_EQ(ChoosePresentMode(modes, true), VK_PRESENT_MODE_IMMEDIATE_KHR);
    }

    TEST(VulkanSwapchainPolicyTest, ChoosePresentModeUncappedWithoutImmediateFallsToMailboxThenFifo) {
        const VkPresentModeKHR withMailbox[] = {VK_PRESENT_MODE_FIFO_KHR, VK_PRESENT_MODE_MAILBOX_KHR};
        const VkPresentModeKHR fifoOnly[] = {VK_PRESENT_MODE_FIFO_KHR};
        EXPECT_EQ(ChoosePresentMode(withMailbox, true), VK_PRESENT_MODE_MAILBOX_KHR);
        EXPECT_EQ(ChoosePresentMode(fifoOnly, true), VK_PRESENT_MODE_FIFO_KHR);
    }

    TEST(VulkanSwapchainPolicyTest, ChoosePresentModeCappedWaitsForTheDisplay) {
        const VkPresentModeKHR all[] = {VK_PRESENT_MODE_FIFO_KHR, VK_PRESENT_MODE_IMMEDIATE_KHR, VK_PRESENT_MODE_MAILBOX_KHR};
        const VkPresentModeKHR noMailbox[] = {VK_PRESENT_MODE_FIFO_KHR, VK_PRESENT_MODE_IMMEDIATE_KHR};
        EXPECT_EQ(ChoosePresentMode(all, false), VK_PRESENT_MODE_FIFO_KHR);
        EXPECT_EQ(ChoosePresentMode(noMailbox, false), VK_PRESENT_MODE_FIFO_KHR);
        EXPECT_EQ(ChoosePresentMode(Span<const VkPresentModeKHR>{}, false), VK_PRESENT_MODE_FIFO_KHR);
    }

    TEST(VulkanSwapchainPolicyTest, IsMinimizedWhenEitherSideIsZero) {
        static_assert(IsMinimized(0, 600) && !IsMinimized(800, 600));
        EXPECT_TRUE(IsMinimized(0, 0));
        EXPECT_TRUE(IsMinimized(0, 600));
        EXPECT_TRUE(IsMinimized(800, 0));
        EXPECT_FALSE(IsMinimized(1, 1));
        EXPECT_FALSE(IsMinimized(1600, 1200));
    }

    TEST(VulkanSwapchainPolicyTest, NeedsRecreateWhenTheSizeDiffers) {
        static_assert(!NeedsRecreate({800, 600}, 800, 600, false));
        const VkExtent2D current{800, 600};
        EXPECT_FALSE(NeedsRecreate(current, 800, 600, false));
        EXPECT_TRUE(NeedsRecreate(current, 801, 600, false));
        EXPECT_TRUE(NeedsRecreate(current, 800, 599, false));
        EXPECT_TRUE(NeedsRecreate(current, 1600, 1200, false));
    }

    TEST(VulkanSwapchainPolicyTest, NeedsRecreateComparesWithTheSizeAskedForNotTheSizeGiven) {
        // The swapchain was asked for 1000 x 700 and the surface gave 998 x 700: the window still has 1000 x 700,
        // so nothing is rebuilt (comparing with the 998 would rebuild on every frame)
        const VkExtent2D requested{1000, 700};
        EXPECT_FALSE(NeedsRecreate(requested, 1000, 700, false));
        EXPECT_TRUE(NeedsRecreate(requested, 1001, 700, false));
    }

    TEST(VulkanSwapchainPolicyTest, NeedsRecreateWhenDirtyEvenAtTheSameSize) {
        EXPECT_TRUE(NeedsRecreate({800, 600}, 800, 600, true));
    }

    TEST(VulkanSwapchainPolicyTest, NeverRecreatesWhileMinimized) {
        EXPECT_FALSE(NeedsRecreate({800, 600}, 0, 0, false));
        EXPECT_FALSE(NeedsRecreate({800, 600}, 0, 0, true));
        EXPECT_FALSE(NeedsRecreate({800, 600}, 800, 0, true));
        EXPECT_FALSE(NeedsRecreate({800, 600}, 0, 600, false));
    }

    TEST(VulkanSwapchainPolicyTest, ChooseExtentTakesTheFixedCurrentExtent) {
        const VkSurfaceCapabilitiesKHR caps = MakeCaps({640, 480}, {1, 1}, {4096, 4096});
        const VkExtent2D extent = ChooseExtent(caps, 1920, 1080);
        EXPECT_EQ(extent.width, 640u);
        EXPECT_EQ(extent.height, 480u);
    }

    TEST(VulkanSwapchainPolicyTest, ChooseExtentTakesThePixelSizeWhenTheSurfaceLeavesItOpen) {
        const VkSurfaceCapabilitiesKHR caps = MakeCaps({kUnset, kUnset}, {16, 16}, {4096, 2160});
        const VkExtent2D extent = ChooseExtent(caps, 1920, 1080);
        EXPECT_EQ(extent.width, 1920u);
        EXPECT_EQ(extent.height, 1080u);
    }

    TEST(VulkanSwapchainPolicyTest, ChooseExtentClampsToTheSurfaceLimits) {
        const VkSurfaceCapabilitiesKHR caps = MakeCaps({kUnset, kUnset}, {16, 32}, {4096, 2160});

        const VkExtent2D small = ChooseExtent(caps, 4, 8);
        EXPECT_EQ(small.width, 16u);
        EXPECT_EQ(small.height, 32u);

        const VkExtent2D large = ChooseExtent(caps, 8000, 5000);
        EXPECT_EQ(large.width, 4096u);
        EXPECT_EQ(large.height, 2160u);
    }

    TEST(VulkanSwapchainPolicyTest, ChooseSurfaceFormatPrefersTheKeptFormat) {
        const Array<VkSurfaceFormatKHR, 3> formats{Format(VK_FORMAT_B8G8R8A8_SRGB), Format(VK_FORMAT_R8G8B8A8_SRGB), Format(VK_FORMAT_B8G8R8A8_UNORM)};

        const auto kept = ChooseSurfaceFormat(formats, VK_FORMAT_R8G8B8A8_SRGB);
        ASSERT_TRUE(kept.has_value());
        EXPECT_EQ(kept->format, VK_FORMAT_R8G8B8A8_SRGB);

        // Nothing to keep, or the kept format is not offered: BGRA8 sRGB
        EXPECT_EQ(ChooseSurfaceFormat(formats)->format, VK_FORMAT_B8G8R8A8_SRGB);
        EXPECT_EQ(ChooseSurfaceFormat(formats, VK_FORMAT_A2B10G10R10_UNORM_PACK32)->format, VK_FORMAT_B8G8R8A8_SRGB);
    }

    TEST(VulkanSwapchainPolicyTest, ChooseSurfaceFormatIgnoresAKeptFormatWithAnotherColorSpace) {
        const Array<VkSurfaceFormatKHR, 2> formats{Format(VK_FORMAT_R8G8B8A8_SRGB, VK_COLOR_SPACE_DISPLAY_P3_NONLINEAR_EXT), Format(VK_FORMAT_B8G8R8A8_SRGB)};

        const auto chosen = ChooseSurfaceFormat(formats, VK_FORMAT_R8G8B8A8_SRGB);
        ASSERT_TRUE(chosen.has_value());
        EXPECT_EQ(chosen->format, VK_FORMAT_B8G8R8A8_SRGB);
        EXPECT_EQ(chosen->colorSpace, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR);
    }

    TEST(VulkanSwapchainPolicyTest, ChooseSurfaceFormatFallsBackToTheFirst) {
        const Array<VkSurfaceFormatKHR, 2> formats{Format(VK_FORMAT_R8G8B8A8_UNORM), Format(VK_FORMAT_B8G8R8A8_UNORM)};

        const auto chosen = ChooseSurfaceFormat(formats);
        ASSERT_TRUE(chosen.has_value());
        EXPECT_EQ(chosen->format, VK_FORMAT_R8G8B8A8_UNORM);
    }

    TEST(VulkanSwapchainPolicyTest, ChooseSurfaceFormatOfAnEmptyListIsEmpty) {
        EXPECT_FALSE(ChooseSurfaceFormat({}).has_value());
        EXPECT_FALSE(ChooseSurfaceFormat({}, VK_FORMAT_B8G8R8A8_SRGB).has_value());
    }

    TEST(VulkanSwapchainPolicyTest, IsSrgbFormatIsTrueOnlyForTheSrgbFormats) {
        static_assert(IsSrgbFormat(VK_FORMAT_B8G8R8A8_SRGB) && !IsSrgbFormat(VK_FORMAT_B8G8R8A8_UNORM));
        for (const VkFormat format : {VK_FORMAT_B8G8R8A8_SRGB, VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_A8B8G8R8_SRGB_PACK32, VK_FORMAT_R8G8B8_SRGB, VK_FORMAT_B8G8R8_SRGB}) {
            EXPECT_TRUE(IsSrgbFormat(format)) << format;
        }
        for (const VkFormat format : {VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_A8B8G8R8_UNORM_PACK32, VK_FORMAT_R8G8B8_UNORM, VK_FORMAT_B8G8R8_UNORM,
                                      VK_FORMAT_A2B10G10R10_UNORM_PACK32, VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_UNDEFINED}) {
            EXPECT_FALSE(IsSrgbFormat(format)) << format;
        }
    }

    TEST(VulkanSwapchainPolicyTest, ChooseImGuiColorModeLinearizesOnlyForAnSrgbSwapchain) {
        static_assert(ChooseImGuiColorMode(VK_FORMAT_B8G8R8A8_SRGB) == ImGuiColorMode::Linearize);
        EXPECT_EQ(ChooseImGuiColorMode(VK_FORMAT_B8G8R8A8_SRGB), ImGuiColorMode::Linearize);
        EXPECT_EQ(ChooseImGuiColorMode(VK_FORMAT_R8G8B8A8_SRGB), ImGuiColorMode::Linearize);
        EXPECT_EQ(ChooseImGuiColorMode(VK_FORMAT_B8G8R8A8_UNORM), ImGuiColorMode::Direct);
        EXPECT_EQ(ChooseImGuiColorMode(VK_FORMAT_UNDEFINED), ImGuiColorMode::Direct);
    }

    TEST(VulkanSwapchainPolicyTest, SrgbToLinearKeepsTheEndsAndDarkensTheMiddle) {
        EXPECT_FLOAT_EQ(SrgbToLinear(0.0f), 0.0f);
        EXPECT_FLOAT_EQ(SrgbToLinear(1.0f), 1.0f);
        EXPECT_NEAR(SrgbToLinear(0.5f), 0.2140f, 1e-4f);
        EXPECT_NEAR(SrgbToLinear(0.04f), 0.04f / 12.92f, 1e-6f);  // the linear segment at the dark end
    }

    TEST(VulkanSwapchainPolicyTest, ImGuiViewportFormatFollowsTheColorMode) {
        static_assert(ImGuiViewportFormat(ImGuiColorMode::Linearize) == VK_FORMAT_B8G8R8A8_SRGB);
        EXPECT_EQ(ImGuiViewportFormat(ImGuiColorMode::Linearize), VK_FORMAT_B8G8R8A8_SRGB);
        EXPECT_EQ(ImGuiViewportFormat(ImGuiColorMode::Direct), VK_FORMAT_B8G8R8A8_UNORM);
    }

    TEST(VulkanSwapchainPolicyTest, TheFormatTheSwapchainPrefersLinearizes) {
        const Array<VkSurfaceFormatKHR, 2> formats{Format(VK_FORMAT_R8G8B8A8_UNORM), Format(VK_FORMAT_B8G8R8A8_SRGB)};
        const auto chosen = ChooseSurfaceFormat(formats);
        ASSERT_TRUE(chosen.has_value());
        EXPECT_EQ(ChooseImGuiColorMode(chosen->format), ImGuiColorMode::Linearize);
        // The viewports then ask for the same kind of format the main window has
        EXPECT_TRUE(IsSrgbFormat(ImGuiViewportFormat(ChooseImGuiColorMode(chosen->format))));
    }

    TEST(VulkanSwapchainPolicyTest, ImagesAreCopySourcesOnlyWhereTheSurfaceOffersIt) {
        // A usage the swapchain was not asked for stays out, whatever the surface offers
        static_assert(ChooseImageUsage(VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT) ==
                      (VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT));
        EXPECT_EQ(ChooseImageUsage(VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT), static_cast<VkImageUsageFlags>(VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT));
    }

    TEST(VulkanSwapchainPolicyTest, AnEightBitImageIsCapturedInTheOrderOfItsFormat) {
        constexpr VkImageUsageFlags kUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        for (const VkFormat format : {VK_FORMAT_B8G8R8A8_SRGB, VK_FORMAT_B8G8R8A8_UNORM}) {
            EXPECT_EQ(ChooseCaptureOrder(kUsage, format), CaptureOrder::Bgra) << format;
        }
        for (const VkFormat format : {VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_R8G8B8A8_UNORM}) {
            EXPECT_EQ(ChooseCaptureOrder(kUsage, format), CaptureOrder::Rgba) << format;
        }
    }

    TEST(VulkanSwapchainPolicyTest, ACaptureIsRefusedWithoutTheUsageOrForAnotherFormat) {
        const auto withoutUsage = ChooseCaptureOrder(VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, VK_FORMAT_B8G8R8A8_SRGB);
        ASSERT_FALSE(withoutUsage.has_value());
        EXPECT_NE(withoutUsage.error().find("copied"), StringView::npos);
        for (const VkFormat format : {VK_FORMAT_A2B10G10R10_UNORM_PACK32, VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_B8G8R8_UNORM, VK_FORMAT_UNDEFINED}) {
            const auto refused = ChooseCaptureOrder(VK_IMAGE_USAGE_TRANSFER_SRC_BIT, format);
            ASSERT_FALSE(refused.has_value()) << format;
            EXPECT_NE(refused.error().find("format"), StringView::npos) << format;
        }
    }

}  // namespace BECore::Tests
