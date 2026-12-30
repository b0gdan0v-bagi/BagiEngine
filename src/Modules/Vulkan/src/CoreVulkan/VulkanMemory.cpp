#include "VulkanMemory.h"

#include <BECore/Logger/LogEvent.h>
#include <CoreVulkan/VulkanDevice.h>
#include <CoreVulkan/VulkanResult.h>

namespace BECore {

    VulkanBufferMemory CreateBufferWithMemory(const VulkanDevice& device, VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags properties, bool logFailure) {
        const VkDevice vkDevice = device.GetDevice();
        const auto succeeded = [logFailure](VkResult result, StringView what) { return logFailure ? VulkanSucceeded(result, what) : result == VK_SUCCESS; };

        VkBufferCreateInfo bufferInfo{};
        bufferInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        bufferInfo.size = size;
        bufferInfo.usage = usage;
        bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

        VulkanBufferMemory result;
        if (!succeeded(vkCreateBuffer(vkDevice, &bufferInfo, nullptr, &result.buffer), "vkCreateBuffer")) {
            return {};
        }

        VkMemoryRequirements requirements{};
        vkGetBufferMemoryRequirements(vkDevice, result.buffer, &requirements);

        VkMemoryAllocateInfo allocInfo{};
        allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        allocInfo.allocationSize = requirements.size;
        allocInfo.memoryTypeIndex = device.FindMemoryType(requirements.memoryTypeBits, properties);

        bool bound = false;
        if (allocInfo.memoryTypeIndex != UINT32_MAX) {
            bound = succeeded(vkAllocateMemory(vkDevice, &allocInfo, nullptr, &result.memory), "vkAllocateMemory") &&
                    succeeded(vkBindBufferMemory(vkDevice, result.buffer, result.memory, 0), "vkBindBufferMemory");
        } else if (logFailure) {
            LOG_ERROR("Vulkan: no memory type with the properties {} takes the buffer", static_cast<uint32_t>(properties));
        }
        if (!bound) {
            vkDestroyBuffer(vkDevice, result.buffer, nullptr);
            vkFreeMemory(vkDevice, result.memory, nullptr);
            return {};
        }
        return result;
    }

    VulkanImageMemory CreateImageWithMemory(const VulkanDevice& device, VkFormat format, VkExtent2D extent, uint32_t levels, VkImageUsageFlags usage) {
        const VkDevice vkDevice = device.GetDevice();

        VkImageCreateInfo imageInfo{};
        imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        imageInfo.imageType = VK_IMAGE_TYPE_2D;
        imageInfo.format = format;
        imageInfo.extent = {extent.width, extent.height, 1};
        imageInfo.mipLevels = levels;
        imageInfo.arrayLayers = 1;
        imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
        imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
        imageInfo.usage = usage;
        imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

        VulkanImageMemory result;
        if (!VulkanSucceeded(vkCreateImage(vkDevice, &imageInfo, nullptr, &result.image), "vkCreateImage")) {
            return {};
        }

        VkMemoryRequirements requirements{};
        vkGetImageMemoryRequirements(vkDevice, result.image, &requirements);

        VkMemoryAllocateInfo allocInfo{};
        allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        allocInfo.allocationSize = requirements.size;
        allocInfo.memoryTypeIndex = device.FindMemoryType(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

        bool bound = false;
        if (allocInfo.memoryTypeIndex == UINT32_MAX) {
            LOG_ERROR("Vulkan: no device-local memory type takes the image");
        } else {
            bound = VulkanSucceeded(vkAllocateMemory(vkDevice, &allocInfo, nullptr, &result.memory), "vkAllocateMemory") &&
                    VulkanSucceeded(vkBindImageMemory(vkDevice, result.image, result.memory, 0), "vkBindImageMemory");
        }
        if (!bound) {
            vkDestroyImage(vkDevice, result.image, nullptr);
            vkFreeMemory(vkDevice, result.memory, nullptr);
            return {};
        }
        return result;
    }

    VkImageView CreateImageView2D(VkDevice device, VkImage image, VkFormat format, VkImageAspectFlags aspect, uint32_t levels) {
        VkImageViewCreateInfo viewInfo{};
        viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        viewInfo.image = image;
        viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
        viewInfo.format = format;
        viewInfo.subresourceRange.aspectMask = aspect;
        viewInfo.subresourceRange.levelCount = levels;
        viewInfo.subresourceRange.layerCount = 1;

        VkImageView view = VK_NULL_HANDLE;
        if (!VulkanSucceeded(vkCreateImageView(device, &viewInfo, nullptr, &view), "vkCreateImageView")) {
            return VK_NULL_HANDLE;
        }
        return view;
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
