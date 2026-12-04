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

    /// A buffer of @p size bytes (not zero) with memory of @p properties of its own. Both handles are null when it cannot be made.
    [[nodiscard]] VulkanBufferMemory CreateBufferWithMemory(const VulkanDevice& device, VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags properties);

    /// A host-visible transfer source of @p size bytes: @p content first, @p appended right after it (together at most @p size bytes), the rest
    /// zero. Both handles are null when it cannot be made.
    [[nodiscard]] VulkanBufferMemory CreateStagingBuffer(const VulkanDevice& device, Span<const std::byte> content, Span<const std::byte> appended, VkDeviceSize size);

}  // namespace BECore
