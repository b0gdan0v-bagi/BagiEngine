#include "VulkanGpuBuffer.h"

#include <BECore/Logger/LogEvent.h>
#include <CoreVulkan/VulkanDevice.h>
#include <CoreVulkan/VulkanMemory.h>

namespace BECore {

    namespace {

        // Submits the copy of the buffer of @p copy into @p destination, with the barrier that makes it visible to the vertex input of every later
        // submit. @p copy gets the command buffer and the fence, also of a copy that failed (false, logged)
        bool SubmitCopyToVertexInput(const VulkanDevice& device, VulkanGpuHandles& copy, VkBuffer destination, VkDeviceSize size) {
            copy.commandBuffer = device.BeginSingleTimeCommands(copy.commandPool);
            if (copy.commandBuffer == VK_NULL_HANDLE) {
                return false;
            }
            const VkBufferCopy region{0, 0, size};
            vkCmdCopyBuffer(copy.commandBuffer, copy.buffer, destination, 1, &region);

            VkBufferMemoryBarrier barrier{};
            barrier.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
            barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            barrier.dstAccessMask = VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_INDEX_READ_BIT;
            barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.buffer = destination;
            barrier.size = size;
            vkCmdPipelineBarrier(copy.commandBuffer, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_VERTEX_INPUT_BIT, 0, 0, nullptr, 1, &barrier, 0, nullptr);

            return device.SubmitSingleTimeCommands(copy.commandBuffer, copy.fence);
        }

    }  // namespace

    IntrusivePtr<VulkanGpuBuffer> VulkanGpuBuffer::Create(const VulkanDevice& device, VkCommandPool commandPool, VulkanRetireQueue& queue, const BufferDesc& desc, Span<const std::byte> initial) {
        BE_PROFILE_SCOPE("VulkanGpuBuffer::Create");
        if (desc.size == 0 || initial.size() > desc.size) {
            LOG_ERROR("Vulkan: buffer '{}' of {} bytes cannot be made with {} bytes of initial data", desc.debugName.ToStringView(), desc.size, initial.size());
            return {};
        }

        const VkBufferUsageFlags usage = desc.usage == BufferUsage::Vertex ? VK_BUFFER_USAGE_VERTEX_BUFFER_BIT : VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
        const VulkanBufferMemory staging = CreateStagingBuffer(device, initial, {}, desc.size);
        VulkanBufferMemory target;
        if (staging.buffer != VK_NULL_HANDLE) {
            target = CreateBufferWithMemory(device, desc.size, usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        }

        VulkanGpuHandles copy;
        copy.buffer = staging.buffer;
        copy.memory = staging.memory;
        copy.commandPool = commandPool;
        VulkanGpuHandles handles;
        handles.buffer = target.buffer;
        handles.memory = target.memory;
        if (target.buffer == VK_NULL_HANDLE || !SubmitCopyToVertexInput(device, copy, target.buffer, desc.size)) {
            copy.Destroy(device.GetDevice());
            handles.Destroy(device.GetDevice());
            LOG_ERROR("Vulkan: buffer '{}' of {} bytes could not be made", desc.debugName.ToStringView(), desc.size);
            return {};
        }

        queue.AddCopy(copy);
        return New<VulkanGpuBuffer>(desc, queue, handles);
    }

}  // namespace BECore
