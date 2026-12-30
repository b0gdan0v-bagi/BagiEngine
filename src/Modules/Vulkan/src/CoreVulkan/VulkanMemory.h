#pragma once

#include <BECore/Types/Containers.h>
#include <cstddef>
#include <vulkan/vulkan.h>

namespace BECore {

    class VulkanDevice;

    /// A buffer and the memory bound to it; the owner destroys the buffer, then frees the memory
    struct VulkanBufferMemory {
        VkBuffer buffer = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
    };

    /// A 2D image and the memory bound to it; the owner destroys the image, then frees the memory
    struct VulkanImageMemory {
        VkImage image = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
    };

    /// An optimally tiled, single-sample 2D image in device-local memory of its own, in the undefined layout. Both handles are null and nothing is
    /// left over when it cannot be made; the step that failed is logged.
    [[nodiscard]] VulkanImageMemory CreateImageWithMemory(const VulkanDevice& device, VkFormat format, VkExtent2D extent, uint32_t levels, VkImageUsageFlags usage);

    /// A view of the first @p levels levels of a 2D image of one layer. Null (logged) when it cannot be made.
    [[nodiscard]] VkImageView CreateImageView2D(VkDevice device, VkImage image, VkFormat format, VkImageAspectFlags aspect, uint32_t levels);

    /// A buffer of @p size bytes (not zero) with memory of @p properties of its own. Both handles are null when it cannot be made; the step that
    /// failed is logged unless @p logFailure is false (a caller that tries again every frame).
    [[nodiscard]] VulkanBufferMemory CreateBufferWithMemory(const VulkanDevice& device, VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags properties, bool logFailure = true);

    /// A host-visible transfer source of @p size bytes: @p content first, @p appended right after it (together at most @p size bytes), the rest
    /// zero. Both handles are null when it cannot be made.
    [[nodiscard]] VulkanBufferMemory CreateStagingBuffer(const VulkanDevice& device, Span<const std::byte> content, Span<const std::byte> appended, VkDeviceSize size);

}  // namespace BECore
