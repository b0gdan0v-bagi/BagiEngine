#include "VulkanGeometryBuffer.h"

#include <BECore/Logger/LogEvent.h>
#include <CoreVulkan/VulkanDevice.h>
#include <CoreVulkan/VulkanGeometryPolicy.h>

namespace BECore {

    namespace {

        // What a 32-bit index and the components of a vertex ask of an offset
        constexpr VkDeviceSize kAlignment = 4;

        VkDeviceSize AlignUp(VkDeviceSize value, VkDeviceSize alignment = kAlignment) {
            return (value + alignment - 1) / alignment * alignment;
        }

    }  // namespace

    bool VulkanGeometryBuffer::Initialize(const VulkanDevice& device, uint32_t framesInFlight) {
        _device = &device;
        _slots.resize(framesInFlight);
        return true;
    }

    void VulkanGeometryBuffer::Destroy(VkDevice device) {
        for (FrameSlot& slot : _slots) {
            for (Chunk& chunk : slot.chunks) {
                DestroyChunk(device, chunk);
            }
        }
        _slots.clear();
        _device = nullptr;
    }

    void VulkanGeometryBuffer::BeginFrame(uint32_t frameIndex) {
        ASSERT(frameIndex < _slots.size());
        FrameSlot& slot = _slots[frameIndex];
        // Judged by what the last frame took, so before the rewind. Without a growth an unused chunk stays: a piece that
        // comes and goes would make and free memory again and again
        if (slot.grown) {
            FreeSupersededChunks(slot);
            slot.grown = false;
        }
        for (Chunk& chunk : slot.chunks) {
            chunk.used = 0;
        }
        slot.current = 0;
    }

    void VulkanGeometryBuffer::DestroyChunk(VkDevice device, Chunk& chunk) {
        if (chunk.mapped != nullptr) {
            vkUnmapMemory(device, chunk.memory);
        }
        if (chunk.buffer != VK_NULL_HANDLE) {
            vkDestroyBuffer(device, chunk.buffer, nullptr);
        }
        if (chunk.memory != VK_NULL_HANDLE) {
            vkFreeMemory(device, chunk.memory, nullptr);
        }
        chunk = {};
    }

    void VulkanGeometryBuffer::FreeSupersededChunks(FrameSlot& slot) {
        VkDeviceSize largest = 0;
        for (const Chunk& chunk : slot.chunks) {
            largest = std::max(largest, chunk.capacity);
        }
        const VkDevice device = _device->GetDevice();
        for (Chunk& chunk : slot.chunks) {
            if (VulkanGeometryPolicy::IsSuperseded(chunk.capacity, chunk.used, largest)) {
                DestroyChunk(device, chunk);
            }
        }
        eastl::erase_if(slot.chunks, [](const Chunk& chunk) { return chunk.buffer == VK_NULL_HANDLE; });
    }

    bool VulkanGeometryBuffer::Allocate(uint32_t frameIndex, VkDeviceSize vertexBytes, VkDeviceSize indexBytes, Allocation& allocation, VkDeviceSize alignment) {
        ASSERT(frameIndex < _slots.size());
        FrameSlot& slot = _slots[frameIndex];

        const VkDeviceSize vertexSize = AlignUp(vertexBytes);
        const VkDeviceSize needed = vertexSize + AlignUp(indexBytes);

        // A power of two of at least kAlignment is a multiple of it
        const VkDeviceSize offsetAlignment = std::max(alignment, kAlignment);

        // Move on to the first chunk with room; a chunk that cannot take this piece stays full for the rest of the frame
        while (slot.current < slot.chunks.size() && slot.chunks[slot.current].capacity < AlignUp(slot.chunks[slot.current].used, offsetAlignment) + needed) {
            ++slot.current;
        }
        if (slot.current == slot.chunks.size() && !CreateChunk(slot, needed)) {
            return false;
        }

        Chunk& chunk = slot.chunks[slot.current];
        auto* base = static_cast<uint8_t*>(chunk.mapped);
        const VkDeviceSize offset = AlignUp(chunk.used, offsetAlignment);
        allocation.buffer = chunk.buffer;
        allocation.vertexOffset = offset;
        allocation.indexOffset = offset + vertexSize;
        allocation.vertices = base + allocation.vertexOffset;
        allocation.indices = base + allocation.indexOffset;
        chunk.used = offset + needed;
        return true;
    }

    VkDeviceSize VulkanGeometryBuffer::GetCapacity() const {
        VkDeviceSize total = 0;
        for (const FrameSlot& slot : _slots) {
            for (const Chunk& chunk : slot.chunks) {
                total += chunk.capacity;
            }
        }
        return total;
    }

    bool VulkanGeometryBuffer::CreateChunk(FrameSlot& slot, VkDeviceSize needed) {
        const VkDevice device = _device->GetDevice();
        Chunk chunk;
        chunk.capacity = VulkanGeometryPolicy::ChunkCapacity(needed);

        VkBufferCreateInfo bufferInfo{};
        bufferInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        bufferInfo.size = chunk.capacity;
        bufferInfo.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (vkCreateBuffer(device, &bufferInfo, nullptr, &chunk.buffer) != VK_SUCCESS) {
            LOG_ERROR("VulkanGeometryBuffer: failed to create a buffer");
            return false;
        }

        VkMemoryRequirements memReqs{};
        vkGetBufferMemoryRequirements(device, chunk.buffer, &memReqs);
        const uint32_t memType = _device->FindMemoryType(memReqs.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        if (memType == UINT32_MAX) {
            LOG_ERROR("VulkanGeometryBuffer: no host-visible, host-coherent memory type");
            vkDestroyBuffer(device, chunk.buffer, nullptr);
            return false;
        }

        VkMemoryAllocateInfo allocInfo{};
        allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        allocInfo.allocationSize = memReqs.size;
        allocInfo.memoryTypeIndex = memType;
        if (vkAllocateMemory(device, &allocInfo, nullptr, &chunk.memory) != VK_SUCCESS) {
            LOG_ERROR("VulkanGeometryBuffer: failed to allocate memory for a buffer");
            vkDestroyBuffer(device, chunk.buffer, nullptr);
            return false;
        }

        if (vkBindBufferMemory(device, chunk.buffer, chunk.memory, 0) != VK_SUCCESS || vkMapMemory(device, chunk.memory, 0, chunk.capacity, 0, &chunk.mapped) != VK_SUCCESS) {
            LOG_ERROR("VulkanGeometryBuffer: failed to bind or map a buffer");
            vkDestroyBuffer(device, chunk.buffer, nullptr);
            vkFreeMemory(device, chunk.memory, nullptr);
            return false;
        }

        slot.chunks.push_back(chunk);
        slot.grown = true;
        return true;
    }

}  // namespace BECore
