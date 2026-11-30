#include <CoreVulkan/VulkanDevice.h>
#include <Vulkan/VulkanTestSupport.h>
#include <cstdio>

namespace BECore::Tests {

    namespace {

        void PrintAdapter(size_t index, VkPhysicalDevice adapter) {
            VkPhysicalDeviceDriverProperties driver{};
            driver.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES;
            VkPhysicalDeviceProperties2 properties{};
            properties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
            properties.pNext = &driver;
            vkGetPhysicalDeviceProperties2(adapter, &properties);
            std::printf("Vulkan adapter %zu: %s, driver %s %s\n", index, properties.properties.deviceName, driver.driverName, driver.driverInfo);
        }

        VkQueueFlags QueueFlagsOf(VkPhysicalDevice adapter, uint32_t family) {
            uint32_t count = 0;
            vkGetPhysicalDeviceQueueFamilyProperties(adapter, &count, nullptr);
            Vector<VkQueueFamilyProperties> families(count);
            vkGetPhysicalDeviceQueueFamilyProperties(adapter, &count, families.data());
            return family < count ? families[family].queueFlags : 0;
        }

    }  // namespace

    TEST(VulkanHeadlessDeviceTest, EveryAdapterGivesADeviceWithAGraphicsQueueAgainAfterDestroy) {
        // One object for every round: Destroy() has to leave it ready for the next instance
        VulkanDevice device;
        size_t adapterCount = 1;
        for (size_t index = 0; index < adapterCount; ++index) {
            for (int round = 0; round < 2; ++round) {
                const std::expected<void, VulkanDeviceError> instance = device.InitializeHeadlessInstance();
                if (!instance && instance.error() == VulkanDeviceError::NoDriver) {
                    GTEST_SKIP() << kNoVulkanDriverMessage;
                }
                ASSERT_TRUE(instance.has_value());
                const std::expected<Vector<VkPhysicalDevice>, VulkanDeviceError> adapters = device.ListGraphicsDevices();
                if (!adapters && adapters.error() == VulkanDeviceError::NoDriver) {
                    device.Destroy();
                    GTEST_SKIP() << kNoVulkanDriverMessage;
                }
                ASSERT_TRUE(adapters.has_value());
                adapterCount = adapters->size();
                ASSERT_LT(index, adapterCount);
                const VkPhysicalDevice adapter = (*adapters)[index];
                if (round == 0) {
                    PrintAdapter(index, adapter);
                }

                ASSERT_TRUE(device.InitializeHeadlessDevice(adapter).has_value()) << "adapter " << index << ", round " << round;
                EXPECT_NE(device.GetDevice(), VkDevice{VK_NULL_HANDLE});
                EXPECT_NE(device.GetGraphicsQueue(), VkQueue{VK_NULL_HANDLE});
                EXPECT_EQ(device.GetPresentQueue(), device.GetGraphicsQueue());
                EXPECT_TRUE(QueueFlagsOf(adapter, device.GetQueueFamilies().graphicsFamily) & VK_QUEUE_GRAPHICS_BIT);
                EXPECT_EQ(vkQueueWaitIdle(device.GetGraphicsQueue()), VK_SUCCESS);

                device.Destroy();
                EXPECT_EQ(device.GetDevice(), VkDevice{VK_NULL_HANDLE});
                EXPECT_EQ(device.GetInstance(), VkInstance{VK_NULL_HANDLE});
            }
        }
    }

}  // namespace BECore::Tests
