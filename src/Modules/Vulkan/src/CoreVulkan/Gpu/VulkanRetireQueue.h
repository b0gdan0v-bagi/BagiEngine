#pragma once

#include <BECore/Renderer/Gpu/GpuOwned.h>
#include <BECore/Types/Containers.h>
#include <cstddef>
#include <cstdint>
#include <vulkan/vulkan.h>

namespace BECore {

    class VulkanRetireQueue;

    /// The Vulkan handles of one GPU object; a null one is no object
    struct VulkanGpuHandles {
        VkFramebuffer framebuffer = VK_NULL_HANDLE;
        VkRenderPass renderPass = VK_NULL_HANDLE;
        VkPipeline pipeline = VK_NULL_HANDLE;
        VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
        VkDescriptorSet descriptorSet = VK_NULL_HANDLE;
        VkDescriptorPool descriptorPool = VK_NULL_HANDLE;  ///< where descriptorSet is freed to; not owned, and alive while the set is
        VkSampler sampler = VK_NULL_HANDLE;
        VkImageView imageView = VK_NULL_HANDLE;
        VkImage image = VK_NULL_HANDLE;
        VkBuffer buffer = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkCommandBuffer commandBuffer = VK_NULL_HANDLE;  ///< of a submit of the object's own, which uses the handles above
        VkCommandPool commandPool = VK_NULL_HANDLE;      ///< where commandBuffer is freed to; not owned, and alive while the buffer is
        VkFence fence = VK_NULL_HANDLE;                  ///< of that submit, which no frame's fence may cover: the object is not destroyed before it signals

        /// Destroys (or frees) every owned handle and nulls all; the GPU must be done with them
        void Destroy(VkDevice device);
    };

    /// What a resource owns, in a member of it. Releasing it hands the handles to the queue, which destroys them once no frame can use
    /// them; a queue that is destroyed first destroys them at once
    using VulkanOwnedHandles = GpuOwned<VulkanGpuHandles, VulkanRetireQueue>;

    /**
     * Destroys released GPU objects when it is safe: an object released while a frame is recorded, or after it was submitted, may be used by
     * that frame and by the ones before it, so it waits in the list of that frame's slot until the slot's next frame, whose fence wait covers
     * them all. One whose own fence has not signaled by then waits for the slot's turn after it. Nothing waits for the GPU on a release.
     *
     * It also holds what the copies into new buffers read, until each has run (AddCopy()).
     *
     * Main thread only.
     */
    class VulkanRetireQueue {
    public:
        VulkanRetireQueue() = default;
        ~VulkanRetireQueue();

        VulkanRetireQueue(const VulkanRetireQueue&) = delete;
        VulkanRetireQueue& operator=(const VulkanRetireQueue&) = delete;

        /// @p slot is that of the frame being recorded, when one is: what is released before the first BeginFrame() waits for it
        void Initialize(VkDevice device, uint32_t framesInFlight, uint32_t slot);

        /// Takes what a copy submitted on its own reads and is recorded in, with its fence, and destroys it once that has signaled: at a later
        /// BeginFrame() or AddCopy(), so that copies do not pile up where no frame runs. No object released after this call is destroyed before
        /// the copy has run, since the copy may write it and the fence of no slot has to cover a submit made between two frames.
        void AddCopy(const VulkanGpuHandles& copy);

        /// Destroys what the last frame of @p slot left behind, but for what a submit of its own or a copy still uses. Call it after
        /// the fence of the slot was waited on, before the frame records anything; a frame that is then not submitted needs the device idle before
        /// the next call.
        void BeginFrame(uint32_t slot);

        /// Destroys everything: what waits and what the resources still alive own. The GPU must be idle and the device alive. Safe to repeat.
        void Destroy();

        /// How many released objects wait for their frame
        [[nodiscard]] size_t GetPendingCount() const;

        /// How many copies are held: those not seen to have run
        [[nodiscard]] size_t GetCopyCount() const {
            return _copies.size();
        }

    private:
        friend VulkanOwnedHandles;

        struct Released {
            VulkanGpuHandles handles;
            uint64_t copiesBefore = 0;  // how many copies had been added when it was released; each of them may write it
        };

        void Adopt(VulkanOwnedHandles& owned);
        void Release(VulkanOwnedHandles& owned);
        [[nodiscard]] bool IsRunning(VkFence fence) const;
        void DestroyFinishedCopies();
        void DestroyFinished(Vector<Released>& pending);

        VkDevice _device = VK_NULL_HANDLE;
        // The released objects by the slot of the newest frame that may use them
        Vector<Vector<Released>> _pending;
        Vector<VulkanGpuHandles> _copies;  // in the order of their submits, which is the order they run in
        uint64_t _finishedCopies = 0;      // gone from the front of `_copies`
        GpuOwnedList<VulkanOwnedHandles> _owners;
        uint32_t _newestSlot = 0;
    };

}  // namespace BECore
