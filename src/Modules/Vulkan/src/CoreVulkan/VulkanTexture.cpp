#include "VulkanTexture.h"

#include <Generated/VulkanTexture.gen.hpp>

namespace BECore {

    VkDescriptorSet VulkanTexture::FindDescriptorSet(const TextureSampling& sampling) {
        const VkDescriptorSet defaultSet = GetDescriptorSet();
        // Without a set there may be no pipeline left either
        if (defaultSet == VK_NULL_HANDLE || sampling == TextureSampling{}) {
            return defaultSet;
        }
        for (const SampledSet& sampled : _sampledSets) {
            if (sampled.sampling == sampling) {
                return sampled.handles ? sampled.handles->Get().descriptorSet : defaultSet;
            }
        }
        UniquePtr<VulkanOwnedHandles> handles;
        VkDescriptorSet set = defaultSet;
        const VkSampler sampler = _pipeline->FindSampler(_device, sampling);
        if (sampler != VK_NULL_HANDLE) {
            const VulkanTexturePipeline::DescriptorAllocation allocation =
                _pipeline->AllocateDescriptorSet(_device, VkDescriptorImageInfo{sampler, GetImageView(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
            if (allocation.set != VK_NULL_HANDLE) {
                set = allocation.set;
                handles = MakeUnique<VulkanOwnedHandles>(*_queue, VulkanGpuHandles{.descriptorSet = allocation.set, .descriptorPool = allocation.pool});
            }
        }
        // Kept without a set too, so that a failure is neither tried nor logged at every bind
        _sampledSets.push_back(SampledSet{sampling, std::move(handles)});
        return set;
    }

    ResourceState VulkanTexture::GetState() const {
        return _state;
    }

    PoolString VulkanTexture::GetPath() const {
        return _path;
    }

    uint64_t VulkanTexture::GetMemoryUsage() const {
        return _memoryUsage;
    }

    PoolString VulkanTexture::GetTypeName() const {
        return "VulkanTexture"_intern;
    }

    float VulkanTexture::GetWidth() const {
        return _width;
    }

    float VulkanTexture::GetHeight() const {
        return _height;
    }

    bool VulkanTexture::TakeContent(ITexture& fresh) {
        auto* other = dynamic_cast<VulkanTexture*>(&fresh);
        if (!other || other->_state != ResourceState::Loaded) {
            return false;
        }
        std::swap(_pipeline, other->_pipeline);
        std::swap(_queue, other->_queue);
        std::swap(_device, other->_device);
        std::swap(_handles, other->_handles);
        std::swap(_sampledSets, other->_sampledSets);
        std::swap(_state, other->_state);
        std::swap(_width, other->_width);
        std::swap(_height, other->_height);
        std::swap(_mipLevels, other->_mipLevels);
        std::swap(_memoryUsage, other->_memoryUsage);
        return true;
    }

    void VulkanTexture::SetLoaded(PoolString path, VulkanTexturePipeline& pipeline, VulkanRetireQueue& queue, VkDevice device, const VulkanGpuHandles& handles, uint32_t width, uint32_t height,
                                  uint32_t mipLevels, uint64_t memoryUsage) {
        _pipeline = &pipeline;
        _queue = &queue;
        _path = path;
        _device = device;
        _handles = MakeUnique<VulkanOwnedHandles>(queue, handles);
        _width = static_cast<float>(width);
        _height = static_cast<float>(height);
        _mipLevels = mipLevels;
        _memoryUsage = memoryUsage;
        _state = ResourceState::Loaded;
    }

    void VulkanTexture::SetFailed(PoolString path) {
        _path = path;
        _state = ResourceState::Failed;
    }

}  // namespace BECore
