#include <CoreVulkan/VulkanGeometryPolicy.h>
#include <cstdint>
#include <gtest/gtest.h>

namespace BECore::Tests {

    using VulkanGeometryPolicy::ChunkCapacity;
    using VulkanGeometryPolicy::IsSuperseded;
    using VulkanGeometryPolicy::kDefaultChunkBytes;

    TEST(VulkanGeometryPolicyTest, ACapacityHoldsItsPiece) {
        for (const VkDeviceSize needed : {VkDeviceSize{0}, VkDeviceSize{1}, kDefaultChunkBytes - 1, kDefaultChunkBytes, kDefaultChunkBytes + 1, 5 * kDefaultChunkBytes + 3}) {
            EXPECT_GE(ChunkCapacity(needed), needed) << needed;
            EXPECT_GE(ChunkCapacity(needed), kDefaultChunkBytes) << needed;
        }
    }

    TEST(VulkanGeometryPolicyTest, APieceGrowingInSmallStepsMeetsFewCapacities) {
        VkDeviceSize capacity = 0;
        uint32_t capacities = 0;
        for (VkDeviceSize needed = 4096; needed <= 64 * kDefaultChunkBytes; needed += 4096) {
            if (ChunkCapacity(needed) != capacity) {
                capacity = ChunkCapacity(needed);
                ++capacities;
            }
        }
        // One per doubling from the default to 64 times it
        EXPECT_LE(capacities, 7u);
    }

    TEST(VulkanGeometryPolicyTest, OnlyAnUnusedSmallerChunkIsSuperseded) {
        const VkDeviceSize largest = 4 * kDefaultChunkBytes;
        EXPECT_TRUE(IsSuperseded(kDefaultChunkBytes, 0, largest));
        EXPECT_FALSE(IsSuperseded(largest, 0, largest));
        EXPECT_FALSE(IsSuperseded(kDefaultChunkBytes, 4, largest));
    }

}  // namespace BECore::Tests
