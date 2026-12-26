#include "VulkanGpuFrameSets.h"

#include <BECore/Logger/LogEvent.h>
#include <BECore/Renderer/Gpu/GpuTypes.h>

namespace BECore {

    namespace {

        // A frame binds a set per storage block it adds and per screen texture, rarely more than one of each
        constexpr uint32_t kSetsPerPool = 8;

        VkWriteDescriptorSet BufferWrite(VkDescriptorSet set, uint32_t binding, VkDescriptorType type, const VkDescriptorBufferInfo& buffer) {
            VkWriteDescriptorSet write{};
            write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            write.dstSet = set;
            write.dstBinding = binding;
            write.descriptorCount = 1;
            write.descriptorType = type;
            write.pBufferInfo = &buffer;
            return write;
        }

    }  // namespace

    void VulkanGpuFrameSets::Initialize(VkDevice device, VkDescriptorSetLayout setLayout, uint32_t framesInFlight) {
        ASSERT(_device == VK_NULL_HANDLE);
        _device = device;
        _setLayout = setLayout;
        _slots.resize(framesInFlight);
    }

    void VulkanGpuFrameSets::Destroy() {
        if (_device == VK_NULL_HANDLE) {
            return;
        }
        for (const FrameSlot& slot : _slots) {
            for (const VkDescriptorPool pool : slot.pools) {
                vkDestroyDescriptorPool(_device, pool, nullptr);  // takes its sets with it
            }
        }
        _slots.clear();
        _device = VK_NULL_HANDLE;
    }

    void VulkanGpuFrameSets::BeginFrame(uint32_t slot) {
        if (slot < _slots.size()) {
            _slots[slot].used = 0;
        }
    }

    VkDescriptorSet VulkanGpuFrameSets::Get(uint32_t slot, const Key& key) {
        ASSERT(slot < _slots.size());
        FrameSlot& frame = _slots[slot];
        for (size_t i = 0; i < frame.used; ++i) {
            if (frame.entries[i].key == key) {
                return frame.entries[i].set;
            }
        }
        if (frame.used == frame.entries.size() && !AddPool(frame)) {
            return VK_NULL_HANDLE;
        }
        Entry& entry = frame.entries[frame.used++];
        entry.key = key;

        // The range of the constants is the largest block, so a dynamic offset serves a block of any size
        const VkDescriptorBufferInfo constants{key.constants, 0, kMaxFrameConstantsBytes};
        const VkDescriptorBufferInfo storage{key.storage, key.offset, key.size};
        Array<VkWriteDescriptorSet, 2> writes{};
        uint32_t writeCount = 0;
        if (key.constants != VK_NULL_HANDLE) {
            writes[writeCount++] = BufferWrite(entry.set, 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, constants);
        }
        if (key.storage != VK_NULL_HANDLE) {
            writes[writeCount++] = BufferWrite(entry.set, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, storage);
        }
        VkCopyDescriptorSet copy{};
        copy.sType = VK_STRUCTURE_TYPE_COPY_DESCRIPTOR_SET;
        copy.srcSet = key.screen;
        copy.dstSet = entry.set;
        copy.dstBinding = 2;
        copy.descriptorCount = 1;
        vkUpdateDescriptorSets(_device, writeCount, writes.data(), key.screen != VK_NULL_HANDLE ? 1 : 0, &copy);
        return entry.set;
    }

    bool VulkanGpuFrameSets::AddPool(FrameSlot& slot) {
        BE_PROFILE_SCOPE("VulkanGpuFrameSets::AddPool");
        const Array<VkDescriptorPoolSize, 3> sizes{
            {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, kSetsPerPool}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, kSetsPerPool}, {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kSetsPerPool}}};
        VkDescriptorPoolCreateInfo poolInfo{};
        poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        poolInfo.maxSets = kSetsPerPool;
        poolInfo.poolSizeCount = static_cast<uint32_t>(sizes.size());
        poolInfo.pPoolSizes = sizes.data();

        VkDescriptorPool pool = VK_NULL_HANDLE;
        if (vkCreateDescriptorPool(_device, &poolInfo, nullptr, &pool) != VK_SUCCESS) {
            LOG_ERROR("Vulkan: the descriptor pool of set 0 could not be made");
            return false;
        }

        Array<VkDescriptorSetLayout, kSetsPerPool> layouts{};
        layouts.fill(_setLayout);
        VkDescriptorSetAllocateInfo allocInfo{};
        allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        allocInfo.descriptorPool = pool;
        allocInfo.descriptorSetCount = kSetsPerPool;
        allocInfo.pSetLayouts = layouts.data();
        Array<VkDescriptorSet, kSetsPerPool> sets{};
        if (vkAllocateDescriptorSets(_device, &allocInfo, sets.data()) != VK_SUCCESS) {
            LOG_ERROR("Vulkan: the descriptor sets of set 0 could not be made");
            vkDestroyDescriptorPool(_device, pool, nullptr);
            return false;
        }

        slot.pools.push_back(pool);
        for (const VkDescriptorSet set : sets) {
            slot.entries.push_back({set, {}});
        }
        return true;
    }

}  // namespace BECore
