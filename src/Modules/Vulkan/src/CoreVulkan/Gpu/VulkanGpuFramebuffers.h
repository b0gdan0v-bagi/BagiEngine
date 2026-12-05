#pragma once

#include <BECore/Types/Containers.h>
#include <CoreVulkan/Gpu/VulkanRetireQueue.h>
#include <cstddef>
#include <vulkan/vulkan.h>

namespace BECore {

    /**
     * The framebuffers of GPU passes, one per colour view and depth view (null for a pass without that attachment), made on first use and kept until one
     * of its views goes: whoever destroys a view that was used here calls Drop() or Clear(). A dropped framebuffer waits in the retire queue for
     * the frames that may use it.
     */
    class VulkanGpuFramebuffers {
    public:
        void Initialize(VkDevice device, VulkanRetireQueue& queue) {
            _device = device;
            _queue = &queue;
        }

        /// @p renderPass is one of the family the pair belongs to (by the attachments it has): the framebuffer serves them all. At least one view
        /// is given. Null (logged) when it cannot be made.
        [[nodiscard]] VkFramebuffer Get(VkRenderPass renderPass, VkImageView colorView, VkImageView depthView, VkExtent2D extent);

        /// Retires the framebuffers that use @p view
        void Drop(VkImageView view);

        /// Retires all of them. Call it before the queue is destroyed
        void Clear() {
            _entries.clear();
        }

        [[nodiscard]] size_t GetCount() const {
            return _entries.size();
        }

    private:
        struct Entry {
            VkImageView colorView = VK_NULL_HANDLE;
            VkImageView depthView = VK_NULL_HANDLE;
            // The queue keeps the address, so it does not move with the entry
            UniquePtr<VulkanOwnedHandles> framebuffer;
        };

        VkDevice _device = VK_NULL_HANDLE;
        VulkanRetireQueue* _queue = nullptr;
        // A few per target, so a search in order
        Vector<Entry> _entries;
    };

}  // namespace BECore
