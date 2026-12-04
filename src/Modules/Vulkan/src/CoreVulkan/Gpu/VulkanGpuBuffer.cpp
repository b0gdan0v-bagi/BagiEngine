#include "VulkanGpuBuffer.h"

#include <BECore/Logger/LogEvent.h>
#include <CoreVulkan/VulkanDevice.h>
#include <CoreVulkan/VulkanMemory.h>

namespace BECore {

    namespace {

        // Records and runs the copy, with the barrier that makes it visible to the vertex input of later submits
        bool CopyToVertexInput(const VulkanDevice& device, VkCommandPool commandPool, VkBuffer source, VkBuffer destination, VkDeviceSize size) {
            const VkCommandBuffer cmd = device.BeginSingleTimeCommands(commandPool);
            if (cmd == VK_NULL_HANDLE) {
                return false;
            }
            const VkBufferCopy region{0, 0, size};
            vkCmdCopyBuffer(cmd, source, destination, 1, &region);

            VkBufferMemoryBarrier barrier{};
            barrier.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
            barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            barrier.dstAccessMask = VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_INDEX_READ_BIT;
            barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.buffer = destination;
            barrier.size = size;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_VERTEX_INPUT_BIT, 0, 0, nullptr, 1, &barrier, 0, nullptr);

            return device.EndSingleTimeCommands(commandPool, cmd);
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
        const bool copied = target.buffer != VK_NULL_HANDLE && CopyToVertexInput(device, commandPool, staging.buffer, target.buffer, desc.size);

        const VkDevice vkDevice = device.GetDevice();
        vkDestroyBuffer(vkDevice, staging.buffer, nullptr);
        vkFreeMemory(vkDevice, staging.memory, nullptr);
        if (!copied) {
            vkDestroyBuffer(vkDevice, target.buffer, nullptr);
            vkFreeMemory(vkDevice, target.memory, nullptr);
            LOG_ERROR("Vulkan: buffer '{}' of {} bytes could not be made", desc.debugName.ToStringView(), desc.size);
            return {};
        }

        VulkanGpuHandles handles;
        handles.buffer = target.buffer;
        handles.memory = target.memory;
        return New<VulkanGpuBuffer>(desc, queue, handles);
    }

}  // namespace BECore
