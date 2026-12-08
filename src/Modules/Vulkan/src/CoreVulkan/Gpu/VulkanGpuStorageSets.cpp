#include "VulkanGpuStorageSets.h"

#include <BECore/Logger/LogEvent.h>
#include <BECore/Renderer/Gpu/GpuTypes.h>

namespace BECore {

    namespace {

        // A frame binds a pair per storage block it adds, rarely more than one
        constexpr uint32_t kSetsPerPool = 8;

    }  // namespace

    void VulkanGpuStorageSets::Initialize(VkDevice device, VkDescriptorSetLayout setLayout, uint32_t framesInFlight) {
        ASSERT(_device == VK_NULL_HANDLE);
        _device = device;
        _setLayout = setLayout;
        _slots.resize(framesInFlight);
    }

    void VulkanGpuStorageSets::Destroy() {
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

    void VulkanGpuStorageSets::BeginFrame(uint32_t slot) {
        if (slot < _slots.size()) {
            _slots[slot].used = 0;
        }
    }

    VkDescriptorSet VulkanGpuStorageSets::Get(uint32_t slot, const Key& key) {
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
        for (uint32_t binding = 0; binding < writes.size(); ++binding) {
            writes[binding].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[binding].dstSet = entry.set;
            writes[binding].dstBinding = binding;
            writes[binding].descriptorCount = 1;
        }
        writes[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
        writes[0].pBufferInfo = &constants;
        writes[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[1].pBufferInfo = &storage;
        vkUpdateDescriptorSets(_device, static_cast<uint32_t>(writes.size()), writes.data(), 0, nullptr);
        return entry.set;
    }

    bool VulkanGpuStorageSets::AddPool(FrameSlot& slot) {
        BE_PROFILE_SCOPE("VulkanGpuStorageSets::AddPool");
        const Array<VkDescriptorPoolSize, 2> sizes{{{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, kSetsPerPool}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, kSetsPerPool}}};
        VkDescriptorPoolCreateInfo poolInfo{};
        poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        poolInfo.maxSets = kSetsPerPool;
        poolInfo.poolSizeCount = static_cast<uint32_t>(sizes.size());
        poolInfo.pPoolSizes = sizes.data();

        VkDescriptorPool pool = VK_NULL_HANDLE;
        if (vkCreateDescriptorPool(_device, &poolInfo, nullptr, &pool) != VK_SUCCESS) {
            LOG_ERROR("Vulkan: the descriptor pool of the frame storage could not be made");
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
            LOG_ERROR("Vulkan: the descriptor sets of the frame storage could not be made");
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
