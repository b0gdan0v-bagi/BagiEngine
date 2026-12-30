#include "VulkanGeometryBuffer.h"

#include <BECore/Logger/LogEvent.h>
#include <BECore/Math/NumberUtils.h>
#include <CoreVulkan/VulkanDevice.h>
#include <CoreVulkan/VulkanGeometryPolicy.h>
#include <CoreVulkan/VulkanMemory.h>

namespace BECore {

    namespace {

        // What a 32-bit index and the components of a vertex ask of an offset
        constexpr VkDeviceSize kAlignment = 4;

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
        _growFailing = false;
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

        const VkDeviceSize vertexSize = AlignUp(vertexBytes, kAlignment);
        const VkDeviceSize needed = vertexSize + AlignUp(indexBytes, kAlignment);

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

        constexpr VkBufferUsageFlags kUsage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        const VulkanBufferMemory made = CreateBufferWithMemory(*_device, chunk.capacity, kUsage, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, !_growFailing);
        if (made.buffer == VK_NULL_HANDLE) {
            if (!std::exchange(_growFailing, true)) {
                LOG_ERROR("VulkanGeometryBuffer: failed to create a buffer of {} bytes", chunk.capacity);
            }
            return false;
        }
        chunk.buffer = made.buffer;
        chunk.memory = made.memory;

        const VkResult mapped = vkMapMemory(device, chunk.memory, 0, chunk.capacity, 0, &chunk.mapped);
        if (mapped != VK_SUCCESS) {
            if (!std::exchange(_growFailing, true)) {
                LOG_ERROR("VulkanGeometryBuffer: failed to map a buffer of {} bytes (VkResult {})", chunk.capacity, static_cast<int>(mapped));
            }
            vkDestroyBuffer(device, chunk.buffer, nullptr);
            vkFreeMemory(device, chunk.memory, nullptr);
            return false;
        }

        _growFailing = false;
        slot.chunks.push_back(chunk);
        slot.grown = true;
        return true;
    }

}  // namespace BECore
