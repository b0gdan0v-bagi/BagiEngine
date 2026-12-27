#include <CoreVulkan/VulkanDevice.h>
#include <CoreVulkan/VulkanMemory.h>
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

        /// @p body gets a headless device of the adapter and a command pool of its graphics family
        void WithDeviceAndPool(uint32_t adapterIndex, FunctionRef<void(const VulkanDevice& device, VkCommandPool pool)> body) {
            VulkanDevice device;
            ASSERT_TRUE(device.InitializeHeadlessInstance().has_value());
            const std::expected<Vector<VkPhysicalDevice>, VulkanDeviceError> adapters = device.ListGraphicsDevices();
            ASSERT_TRUE(adapters.has_value());
            ASSERT_LT(adapterIndex, adapters->size());
            ASSERT_TRUE(device.InitializeHeadlessDevice((*adapters)[adapterIndex]).has_value());

            VkCommandPoolCreateInfo poolInfo{};
            poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
            poolInfo.queueFamilyIndex = device.GetQueueFamilies().graphicsFamily;
            VkCommandPool pool = VK_NULL_HANDLE;
            ASSERT_EQ(vkCreateCommandPool(device.GetDevice(), &poolInfo, nullptr, &pool), VK_SUCCESS);
            body(device, pool);
            vkDestroyCommandPool(device.GetDevice(), pool, nullptr);
            device.Destroy();
        }

        /// Copies @p content through a single-time submit into a host-visible buffer and returns what the host reads right after the
        /// submit returned; empty when a step failed
        Vector<std::byte> CopyThroughSingleTimeSubmit(const VulkanDevice& device, VkCommandPool pool, Span<const std::byte> content) {
            const VkDevice vkDevice = device.GetDevice();
            const VulkanBufferMemory source = CreateStagingBuffer(device, content, {}, content.size());
            const VulkanBufferMemory destination =
                CreateBufferWithMemory(device, content.size(), VK_BUFFER_USAGE_TRANSFER_DST_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
            Vector<std::byte> read;
            if (source.buffer != VK_NULL_HANDLE && destination.buffer != VK_NULL_HANDLE) {
                const VkCommandBuffer cmd = device.BeginSingleTimeCommands(pool);
                if (cmd != VK_NULL_HANDLE) {
                    const VkBufferCopy region{0, 0, content.size()};
                    vkCmdCopyBuffer(cmd, source.buffer, destination.buffer, 1, &region);
                    void* mapped = nullptr;
                    if (device.EndSingleTimeCommands(pool, cmd) && vkMapMemory(vkDevice, destination.memory, 0, content.size(), 0, &mapped) == VK_SUCCESS) {
                        const auto* bytes = static_cast<const std::byte*>(mapped);
                        read.assign(bytes, bytes + content.size());
                        vkUnmapMemory(vkDevice, destination.memory);
                    }
                }
            }
            for (const VulkanBufferMemory& made : {source, destination}) {
                vkDestroyBuffer(vkDevice, made.buffer, nullptr);
                vkFreeMemory(vkDevice, made.memory, nullptr);
            }
            return read;
        }

    }  // namespace

    TEST(VulkanHeadlessDeviceTest, EveryAdapterGivesADeviceWithAGraphicsQueueAgainAfterDestroy) {
        KeepVulkanDriversLoaded();
        // One object for every round: Destroy() has to leave it ready for the next instance
        VulkanDevice device;
        size_t adapterCount = 1;
        for (size_t index = 0; index < adapterCount; ++index) {
            for (int round = 0; round < 2; ++round) {
                const std::expected<void, VulkanDeviceError> instance = device.InitializeHeadlessInstance();
                if (!instance && instance.error() == VulkanDeviceError::NoDriver && VulkanDriverPresence().MayBeAbsent("Vulkan")) {
                    GTEST_SKIP() << kNoVulkanDriverMessage;
                }
                ASSERT_TRUE(instance.has_value());
                const std::expected<Vector<VkPhysicalDevice>, VulkanDeviceError> adapters = device.ListGraphicsDevices();
                if (!adapters && adapters.error() == VulkanDeviceError::NoDriver && VulkanDriverPresence().MayBeAbsent("Vulkan")) {
                    device.Destroy();
                    GTEST_SKIP() << kNoVulkanDriverMessage;
                }
                ASSERT_TRUE(adapters.has_value());
                VulkanDriverPresence().MarkSeen();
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

    // A submit that was not waited for reads zeros on a real GPU, but not on every driver (a software one finishes inside the submit), so a
    // pass here is proof only on a device; the fence is made per call, so the second submit must not meet the first one's fence
    TEST(VulkanHeadlessDeviceTest, ASingleTimeSubmitHasFinishedWhenItReturnsAndOnesAfterItDoToo) {
        ForEachAdapter([](uint32_t adapter) {
            WithDeviceAndPool(adapter, [](const VulkanDevice& device, VkCommandPool pool) {
                Vector<std::byte> first(256, std::byte{0x5A});
                Vector<std::byte> second(1024, std::byte{0xC3});
                EXPECT_EQ(CopyThroughSingleTimeSubmit(device, pool, first), first);
                EXPECT_EQ(CopyThroughSingleTimeSubmit(device, pool, second), second);
            });
        });
    }

}  // namespace BECore::Tests
