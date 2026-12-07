#pragma once

#include <BECore/Types/Containers.h>
#include <cstddef>
#include <cstdint>
#include <vulkan/vulkan.h>

namespace BECore {

    class VulkanDevice;

    /**
     * The memory of the Frame constant blocks: per frame in flight a list of mapped uniform buffers, each with a descriptor set of the Frame set
     * layout (a dynamic uniform buffer at binding 0). Write() hands every block a place of its own, so a recorded draw keeps its constants.
     * BeginFrame() rewinds a slot; call it only after the fence of that slot was waited on. The buffers are kept, so a steady scene allocates
     * nothing after its first frames. Main thread only.
     */
    class VulkanGpuUniformRing {
    public:
        /// Where a block lies: bind `set` with the dynamic offset `offset`, or a set of another layout that names `buffer` at its binding 0
        struct Block {
            VkDescriptorSet set = VK_NULL_HANDLE;
            VkBuffer buffer = VK_NULL_HANDLE;
            uint32_t offset = 0;
        };

        /// How many blocks one buffer holds
        static constexpr uint32_t kBlocksPerChunk = 64;

        VulkanGpuUniformRing() = default;
        ~VulkanGpuUniformRing() = default;

        VulkanGpuUniformRing(const VulkanGpuUniformRing&) = delete;
        VulkanGpuUniformRing& operator=(const VulkanGpuUniformRing&) = delete;

        void Initialize(const VulkanDevice& device, VkDescriptorSetLayout setLayout, uint32_t framesInFlight);
        /// The GPU must be idle. Safe to repeat
        void Destroy();

        void BeginFrame(uint32_t slot);

        /// Copies @p bytes (at most kMaxFrameConstantsBytes) into the memory of @p slot. Nothing (logged) when the memory cannot be had
        [[nodiscard]] Optional<Block> Write(uint32_t slot, Span<const std::byte> bytes);

    private:
        struct Chunk {
            VkBuffer buffer = VK_NULL_HANDLE;
            VkDeviceMemory memory = VK_NULL_HANDLE;
            VkDescriptorPool pool = VK_NULL_HANDLE;
            VkDescriptorSet set = VK_NULL_HANDLE;
            std::byte* mapped = nullptr;
        };

        struct FrameSlot {
            Vector<Chunk> chunks;
            uint32_t used = 0;  ///< blocks handed out in this frame
        };

        [[nodiscard]] bool AddChunk(FrameSlot& slot);
        void DestroyChunk(const Chunk& chunk) const;

        const VulkanDevice* _device = nullptr;
        VkDescriptorSetLayout _setLayout = VK_NULL_HANDLE;
        // From one block to the next: the block size rounded up to what a dynamic offset must be a multiple of
        uint32_t _stride = 0;
        Vector<FrameSlot> _slots;
    };

}  // namespace BECore
