#pragma once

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

    /**
     * The handles a resource owns, for as long as it lives: a member of the resource. Its destructor hands them to the queue, which destroys them
     * once no frame can use them. When the queue is destroyed first, it destroys them at once, Get() answers null handles from then on and the
     * destructor does nothing.
     */
    class VulkanOwnedHandles {
    public:
        /// @p queue is initialized
        VulkanOwnedHandles(VulkanRetireQueue& queue, const VulkanGpuHandles& handles);
        ~VulkanOwnedHandles();

        // The queue keeps the address
        VulkanOwnedHandles(const VulkanOwnedHandles&) = delete;
        VulkanOwnedHandles& operator=(const VulkanOwnedHandles&) = delete;

        [[nodiscard]] const VulkanGpuHandles& Get() const {
            return _handles;
        }

    private:
        friend class VulkanRetireQueue;

        VulkanRetireQueue* _queue = nullptr;
        VulkanGpuHandles _handles;
    };

    /**
     * Destroys released GPU objects when it is safe: an object released while a frame is recorded, or after it was submitted, may be used by
     * that frame and by the ones before it, so it waits in the list of that frame's slot until the slot's next frame, whose fence wait covers
     * them all. One whose own fence has not signaled by then waits for the slot's turn after it. Nothing waits for the GPU on a release.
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

        /// Destroys what the last frame of @p slot left behind, but for what a submit of its own still uses. Call it after the fence of the slot
        /// was waited on, before the frame records anything; a frame that is then not submitted needs the device idle before the next call.
        void BeginFrame(uint32_t slot);

        /// Destroys everything: what waits and what the resources still alive own. The GPU must be idle and the device alive. Safe to repeat.
        void Destroy();

        /// How many released objects wait for their frame
        [[nodiscard]] size_t GetPendingCount() const;

    private:
        friend class VulkanOwnedHandles;

        void Adopt(VulkanOwnedHandles& owner);
        void Release(VulkanOwnedHandles& owner);
        void DestroyFinished(Vector<VulkanGpuHandles>& pending);
        void DestroyPending(Vector<VulkanGpuHandles>& pending);

        VkDevice _device = VK_NULL_HANDLE;
        // The released objects by the slot of the newest frame that may use them
        Vector<Vector<VulkanGpuHandles>> _pending;
        Vector<VulkanOwnedHandles*> _owners;
        uint32_t _newestSlot = 0;
    };

}  // namespace BECore
