#pragma once

#include <algorithm>
#include <bit>
#include <vulkan/vulkan.h>

/**
 * The sizes of the chunks of `VulkanGeometryBuffer` and when one goes, as pure functions. Header only and free of any
 * Vulkan call, so a test checks them without a device (`tests/BECore/VulkanGeometryPolicyTest.cpp`).
 */
namespace BECore::VulkanGeometryPolicy {

    constexpr VkDeviceSize kDefaultChunkBytes = 1024 * 1024;

    /// The size of a new chunk for a piece of @p needed bytes: a power of two, so a piece that grows frame by frame
    /// asks for a new chunk a logarithmic number of times
    [[nodiscard]] constexpr VkDeviceSize ChunkCapacity(VkDeviceSize needed) {
        return std::bit_ceil(std::max(needed, kDefaultChunkBytes));
    }

    /// Whether a chunk is to be freed after a growth of its frame slot: the last frame took nothing from it and a
    /// larger chunk is there
    [[nodiscard]] constexpr bool IsSuperseded(VkDeviceSize capacity, VkDeviceSize used, VkDeviceSize largest) {
        return used == 0 && capacity < largest;
    }

}  // namespace BECore::VulkanGeometryPolicy
