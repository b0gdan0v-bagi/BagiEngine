#include <Common/LogRecorder.h>
#include <CoreVulkan/VulkanResult.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    TEST(VulkanResultTest, SuccessIsTrueAndLogsNothing) {
        LogRecorder log;

        EXPECT_TRUE(VulkanSucceeded(VK_SUCCESS, "vkCreateImage"));
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Error, {}), 0u);
    }

    TEST(VulkanResultTest, AFailureLogsOneErrorWithTheCallAndTheResult) {
        LogRecorder log;

        EXPECT_FALSE(VulkanSucceeded(VK_ERROR_OUT_OF_HOST_MEMORY, "vkAllocateMemory"));
        EXPECT_FALSE(VulkanSucceeded(VK_ERROR_DEVICE_LOST, "vkQueueSubmit"));
        LogEvent::Flush();

        const Vector<String> memory = log.Messages(LogLevel::Error, {"vkAllocateMemory", "VkResult -1"});
        EXPECT_EQ(memory.size(), 1u);
        const Vector<String> lost = log.Messages(LogLevel::Error, {"vkQueueSubmit", "VkResult -4"});
        EXPECT_EQ(lost.size(), 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {}), 2u);
    }

    TEST(VulkanResultTest, ASuccessCodeThatIsNotVkSuccessIsAFailure) {
        LogRecorder log;

        EXPECT_FALSE(VulkanSucceeded(VK_INCOMPLETE, "vkGetSwapchainImagesKHR"));
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Error, {"vkGetSwapchainImagesKHR", "VkResult 5"}), 1u);
    }

}  // namespace BECore::Tests
