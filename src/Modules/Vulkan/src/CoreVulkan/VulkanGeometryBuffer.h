#pragma once

#include <BECore/Types/Types.h>
#include <EASTL/vector.h>
#include <cstddef>
#include <cstdint>
#include <vulkan/vulkan.h>

namespace BECore {

    class VulkanDevice;

    /**
     * Vertex, index and storage memory for the draws of one frame, one set per frame in flight.
     *
     * A frame slot owns a list of host-visible, host-coherent buffers that stay mapped. Allocate() hands out a piece of
     * the current buffer (vertices first, then indices, both 4-byte aligned) and adds a bigger buffer when the piece does
     * not fit, so a draw already recorded never points at memory that moved. BeginFrame() of a slot rewinds it; call it
     * only after the fence of that slot has been waited on, since the GPU may still read the slot's data until then.
     * The buffers are kept for later frames, so a steady or shrinking scene makes and frees nothing after its first
     * frames. A new buffer has a power-of-two size (VulkanGeometryPolicy), and only the BeginFrame() that follows a
     * growth of its slot frees: the buffers the last frame left unused that are smaller than the largest one.
     *
     * Main thread only, like every GPU call.
     */
    class VulkanGeometryBuffer {
    public:
        /// A piece of one buffer, written by the caller
        struct Allocation {
            VkBuffer buffer = VK_NULL_HANDLE;
            VkDeviceSize vertexOffset = 0;
            VkDeviceSize indexOffset = 0;
            void* vertices = nullptr;
            void* indices = nullptr;
        };

        VulkanGeometryBuffer() = default;
        ~VulkanGeometryBuffer() = default;

        VulkanGeometryBuffer(const VulkanGeometryBuffer&) = delete;
        VulkanGeometryBuffer& operator=(const VulkanGeometryBuffer&) = delete;

        bool Initialize(const VulkanDevice& device, uint32_t framesInFlight);
        /// The GPU must be idle
        void Destroy(VkDevice device);

        void BeginFrame(uint32_t frameIndex);

        /// False when the memory cannot be had (logged once until a buffer is made again); the draw is then skipped. @p alignment: a power of two the offset of the piece is a
        /// multiple of besides 4, what a storage buffer descriptor asks for
        bool Allocate(uint32_t frameIndex, VkDeviceSize vertexBytes, VkDeviceSize indexBytes, Allocation& allocation, VkDeviceSize alignment = 1);

        /// The total size of the buffers the slots hold, in bytes (a test and the log use it)
        [[nodiscard]] VkDeviceSize GetCapacity() const;

    private:
        struct Chunk {
            VkBuffer buffer = VK_NULL_HANDLE;
            VkDeviceMemory memory = VK_NULL_HANDLE;
            void* mapped = nullptr;
            VkDeviceSize capacity = 0;
            VkDeviceSize used = 0;
        };

        struct FrameSlot {
            Vector<Chunk> chunks;
            // The chunk the next piece comes from; the ones before it are full for this frame
            size_t current = 0;
            // A chunk was added since the last BeginFrame() of the slot
            bool grown = false;
        };

        static void DestroyChunk(VkDevice device, Chunk& chunk);
        void FreeSupersededChunks(FrameSlot& slot);
        bool CreateChunk(FrameSlot& slot, VkDeviceSize needed);

        const VulkanDevice* _device = nullptr;
        // The last attempt to add a buffer failed: the draws try again every frame, and only the first failure is logged
        bool _growFailing = false;
        Vector<FrameSlot> _slots;
    };

}  // namespace BECore
