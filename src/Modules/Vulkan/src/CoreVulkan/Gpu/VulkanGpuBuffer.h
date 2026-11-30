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

        /// Makes the buffer and copies @p initial into it through a staging buffer, in a command buffer of @p commandPool that is submitted and
        /// waited for. Empty (logged) when the size is zero, @p initial is longer than the buffer or the backend fails. Main thread only.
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
