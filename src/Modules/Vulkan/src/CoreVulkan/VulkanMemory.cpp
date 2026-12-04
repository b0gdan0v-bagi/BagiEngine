#include "VulkanMemory.h"

#include <CoreVulkan/VulkanDevice.h>

namespace BECore {

    VulkanBufferMemory CreateBufferWithMemory(const VulkanDevice& device, VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags properties) {
        const VkDevice vkDevice = device.GetDevice();

        VkBufferCreateInfo bufferInfo{};
        bufferInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        bufferInfo.size = size;
        bufferInfo.usage = usage;
        bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

        VulkanBufferMemory result;
        if (vkCreateBuffer(vkDevice, &bufferInfo, nullptr, &result.buffer) != VK_SUCCESS) {
            return {};
        }

        VkMemoryRequirements requirements{};
        vkGetBufferMemoryRequirements(vkDevice, result.buffer, &requirements);

        VkMemoryAllocateInfo allocInfo{};
        allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        allocInfo.allocationSize = requirements.size;
        allocInfo.memoryTypeIndex = device.FindMemoryType(requirements.memoryTypeBits, properties);

        if (allocInfo.memoryTypeIndex == UINT32_MAX || vkAllocateMemory(vkDevice, &allocInfo, nullptr, &result.memory) != VK_SUCCESS ||
            vkBindBufferMemory(vkDevice, result.buffer, result.memory, 0) != VK_SUCCESS) {
            vkDestroyBuffer(vkDevice, result.buffer, nullptr);
            vkFreeMemory(vkDevice, result.memory, nullptr);
            return {};
        }
        return result;
    }

    VulkanBufferMemory CreateStagingBuffer(const VulkanDevice& device, Span<const std::byte> content, Span<const std::byte> appended, VkDeviceSize size) {
        ASSERT(content.size() + appended.size() <= size);
        const VulkanBufferMemory staging = CreateBufferWithMemory(device, size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        if (staging.buffer == VK_NULL_HANDLE) {
            return {};
        }

        const VkDevice vkDevice = device.GetDevice();
        void* mapped = nullptr;
        if (vkMapMemory(vkDevice, staging.memory, 0, size, 0, &mapped) != VK_SUCCESS) {
            vkDestroyBuffer(vkDevice, staging.buffer, nullptr);
            vkFreeMemory(vkDevice, staging.memory, nullptr);
            return {};
        }
        auto* bytes = static_cast<std::byte*>(mapped);
        size_t filled = 0;
        for (const Span<const std::byte> part : {content, appended}) {
            if (!part.empty()) {  // an empty span may have no data pointer, which memcpy must not get
                std::memcpy(bytes + filled, part.data(), part.size());
                filled += part.size();
            }
        }
        std::memset(bytes + filled, 0, static_cast<size_t>(size) - filled);
        vkUnmapMemory(vkDevice, staging.memory);
        return staging;
    }

}  // namespace BECore
