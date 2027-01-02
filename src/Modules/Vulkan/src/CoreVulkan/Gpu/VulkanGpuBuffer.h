#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/Gpu/IGpuBuffer.h>
#include <BECore/Types/Containers.h>
#include <CoreVulkan/Gpu/VulkanRetireQueue.h>
#include <cstddef>
#include <vulkan/vulkan.h>

namespace BECore {

    class VulkanDevice;

    /// A vertex or an index buffer in device-local memory
    class VulkanGpuBuffer final : public IGpuBuffer {
    public:
        VulkanGpuBuffer(const BufferDesc& desc, VulkanRetireQueue& queue, const VulkanGpuHandles& handles) : _desc(desc), _handles(queue, handles) {}

        /// Makes the buffer and submits the copy of @p initial into it, which nothing waits for: any later submit on the graphics queue may read the
        /// buffer. What the copy uses, with its command buffer of @p commandPool, goes to @p queue (VulkanRetireQueue::AddCopy()). Empty
        /// (logged) when the size is zero, @p initial is longer than the buffer or the backend fails. Main thread only.
        [[nodiscard]] static IntrusivePtr<VulkanGpuBuffer> Create(const VulkanDevice& device, VkCommandPool commandPool, VulkanRetireQueue& queue, const BufferDesc& desc,
                                                                  Span<const std::byte> initial);

        const BufferDesc& GetDesc() const override {
            return _desc;
        }
        /// Null once the owner of the queue is destroyed
        [[nodiscard]] VkBuffer GetVkBuffer() const {
            return _handles.Get().buffer;
        }

    private:
        BufferDesc _desc;
        VulkanOwnedHandles _handles;
    };

}  // namespace BECore
