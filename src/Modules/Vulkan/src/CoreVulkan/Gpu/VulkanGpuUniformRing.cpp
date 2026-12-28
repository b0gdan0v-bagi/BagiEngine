#include "VulkanGpuUniformRing.h"

#include <BECore/Logger/LogEvent.h>
#include <BECore/Math/NumberUtils.h>
#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <CoreVulkan/VulkanDevice.h>
#include <CoreVulkan/VulkanMemory.h>

namespace BECore {

    void VulkanGpuUniformRing::Initialize(const VulkanDevice& device, VkDescriptorSetLayout setLayout, uint32_t framesInFlight) {
        ASSERT(_device == nullptr);
        _device = &device;
        _setLayout = setLayout;
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(device.GetPhysicalDevice(), &properties);
        // A power of two, by the specification
        const uint32_t alignment = std::max(static_cast<uint32_t>(properties.limits.minUniformBufferOffsetAlignment), 1u);
        _stride = AlignUp(static_cast<uint32_t>(kMaxFrameConstantsBytes), alignment);
        _slots.resize(framesInFlight);
    }

    void VulkanGpuUniformRing::Destroy() {
        if (_device == nullptr) {
            return;
        }
        for (const FrameSlot& slot : _slots) {
            for (const Chunk& chunk : slot.chunks) {
                DestroyChunk(chunk);
            }
        }
        _slots.clear();
        _device = nullptr;
    }

    void VulkanGpuUniformRing::BeginFrame(uint32_t slot) {
        if (slot < _slots.size()) {
            _slots[slot].used = 0;
        }
    }

    Optional<VulkanGpuUniformRing::Block> VulkanGpuUniformRing::Write(uint32_t slot, Span<const std::byte> bytes) {
        ASSERT(slot < _slots.size() && bytes.size() <= kMaxFrameConstantsBytes);
        FrameSlot& frame = _slots[slot];
        const uint32_t chunkIndex = frame.used / kBlocksPerChunk;
        if (chunkIndex >= frame.chunks.size() && !AddChunk(frame)) {
            return {};
        }
        const Chunk& chunk = frame.chunks[chunkIndex];
        const uint32_t offset = (frame.used % kBlocksPerChunk) * _stride;
        std::memcpy(chunk.mapped + offset, bytes.data(), bytes.size());
        ++frame.used;
        return Block{chunk.set, chunk.buffer, offset};
    }

    bool VulkanGpuUniformRing::AddChunk(FrameSlot& slot) {
        BE_PROFILE_SCOPE("VulkanGpuUniformRing::AddChunk");
        const VkDevice device = _device->GetDevice();
        const VkDeviceSize size = static_cast<VkDeviceSize>(_stride) * kBlocksPerChunk;

        Chunk chunk;
        const VulkanBufferMemory buffer = CreateBufferWithMemory(*_device, size, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        chunk.buffer = buffer.buffer;
        chunk.memory = buffer.memory;

        VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1};
        VkDescriptorPoolCreateInfo poolInfo{};
        poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        poolInfo.maxSets = 1;
        poolInfo.poolSizeCount = 1;
        poolInfo.pPoolSizes = &poolSize;

        void* mapped = nullptr;
        bool made =
            chunk.buffer != VK_NULL_HANDLE && vkMapMemory(device, chunk.memory, 0, size, 0, &mapped) == VK_SUCCESS && vkCreateDescriptorPool(device, &poolInfo, nullptr, &chunk.pool) == VK_SUCCESS;
        if (made) {
            VkDescriptorSetAllocateInfo allocInfo{};
            allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
            allocInfo.descriptorPool = chunk.pool;
            allocInfo.descriptorSetCount = 1;
            allocInfo.pSetLayouts = &_setLayout;
            made = vkAllocateDescriptorSets(device, &allocInfo, &chunk.set) == VK_SUCCESS;
        }
        if (!made) {
            DestroyChunk(chunk);
            LOG_ERROR("Vulkan: the memory of the frame constants could not be made");
            return false;
        }
        chunk.mapped = static_cast<std::byte*>(mapped);

        // The range is the largest block, so a dynamic offset serves a block of any size
        const VkDescriptorBufferInfo bufferInfo{chunk.buffer, 0, kMaxFrameConstantsBytes};
        VkWriteDescriptorSet write{};
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = chunk.set;
        write.dstBinding = 0;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
        write.pBufferInfo = &bufferInfo;
        vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);

        slot.chunks.push_back(chunk);
        return true;
    }

    void VulkanGpuUniformRing::DestroyChunk(const Chunk& chunk) const {
        const VkDevice device = _device->GetDevice();
        // Freeing the memory unmaps it, and the pool takes its set with it
        vkDestroyDescriptorPool(device, chunk.pool, nullptr);
        vkDestroyBuffer(device, chunk.buffer, nullptr);
        vkFreeMemory(device, chunk.memory, nullptr);
    }

}  // namespace BECore
