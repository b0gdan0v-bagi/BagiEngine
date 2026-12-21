#include "VulkanTexturePipeline.h"

#include <BECore/Logger/LogEvent.h>
#include <CoreVulkan/VulkanResult.h>
#include <CoreVulkan/VulkanTexture.h>

namespace BECore {

    namespace {

        // The two results of a pool without room
        bool IsPoolFull(VkResult result) {
            return result == VK_ERROR_OUT_OF_POOL_MEMORY || result == VK_ERROR_FRAGMENTED_POOL;
        }

    }  // namespace

    bool VulkanTexturePipeline::Initialize(VkDevice device) {
        VkDescriptorSetLayoutBinding samplerBinding{};
        samplerBinding.binding = 0;
        samplerBinding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        samplerBinding.descriptorCount = 1;
        samplerBinding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        samplerBinding.pImmutableSamplers = nullptr;

        VkDescriptorSetLayoutCreateInfo layoutInfo{};
        layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        layoutInfo.bindingCount = 1;
        layoutInfo.pBindings = &samplerBinding;

        if (vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &_descriptorSetLayout) != VK_SUCCESS) {
            LOG_ERROR("VulkanTexturePipeline: failed to create descriptor set layout");
            return false;
        }

        if (CreateDescriptorPool(device) == VK_NULL_HANDLE) {
            return false;
        }

        VkSamplerCreateInfo samplerInfo{};
        samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        samplerInfo.magFilter = VK_FILTER_LINEAR;
        samplerInfo.minFilter = VK_FILTER_LINEAR;
        samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        samplerInfo.anisotropyEnable = VK_FALSE;
        samplerInfo.maxAnisotropy = 1.0f;
        samplerInfo.borderColor = VK_BORDER_COLOR_INT_OPAQUE_BLACK;
        samplerInfo.unnormalizedCoordinates = VK_FALSE;
        samplerInfo.compareEnable = VK_FALSE;
        samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
        // A texture's own level count bounds the read; the default of zero would never leave level 0
        samplerInfo.maxLod = VK_LOD_CLAMP_NONE;

        if (vkCreateSampler(device, &samplerInfo, nullptr, &_sampler) != VK_SUCCESS) {
            LOG_ERROR("VulkanTexturePipeline: failed to create sampler");
            return false;
        }

        return true;
    }

    void VulkanTexturePipeline::Forget(VulkanTexture& texture) {
        const auto found = std::find(_textures.begin(), _textures.end(), &texture);
        ASSERT(found != _textures.end());
        _textures.erase_unsorted(found);
    }

    void VulkanTexturePipeline::Destroy(VkDevice device) {
        for (VulkanTexture* texture : _textures) {
            texture->DestroyGpuObjects();
        }
        _textures.clear();
        for (VkDescriptorPool pool : _descriptorPools) {
            vkDestroyDescriptorPool(device, pool, nullptr);
        }
        _descriptorPools.clear();
        if (_sampler != VK_NULL_HANDLE) {
            vkDestroySampler(device, _sampler, nullptr);
            _sampler = VK_NULL_HANDLE;
        }
        if (_descriptorSetLayout != VK_NULL_HANDLE) {
            vkDestroyDescriptorSetLayout(device, _descriptorSetLayout, nullptr);
            _descriptorSetLayout = VK_NULL_HANDLE;
        }
    }

    VkDescriptorPool VulkanTexturePipeline::CreateDescriptorPool(VkDevice device) {
        VkDescriptorPoolSize poolSize{};
        poolSize.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        poolSize.descriptorCount = kSetsPerPool;

        VkDescriptorPoolCreateInfo poolInfo{};
        poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        poolInfo.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
        poolInfo.maxSets = kSetsPerPool;
        poolInfo.poolSizeCount = 1;
        poolInfo.pPoolSizes = &poolSize;

        VkDescriptorPool pool = VK_NULL_HANDLE;
        if (!VulkanSucceeded(vkCreateDescriptorPool(device, &poolInfo, nullptr, &pool), "vkCreateDescriptorPool")) {
            return VK_NULL_HANDLE;
        }
        _descriptorPools.push_back(pool);
        return pool;
    }

    VulkanTexturePipeline::DescriptorAllocation VulkanTexturePipeline::AllocateDescriptorSet(VkDevice device, VkImageView imageView) {
        return AllocateDescriptorSet(device, VkDescriptorImageInfo{_sampler, imageView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
    }

    VulkanTexturePipeline::DescriptorAllocation VulkanTexturePipeline::AllocateDescriptorSet(VkDevice device, const VkDescriptorImageInfo& image) {
        if (_descriptorPools.empty()) {
            LOG_ERROR("VulkanTexturePipeline: AllocateDescriptorSet before Initialize");
            return {};
        }

        VkDescriptorSetAllocateInfo allocInfo{};
        allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        allocInfo.descriptorSetCount = 1;
        allocInfo.pSetLayouts = &_descriptorSetLayout;

        VkDescriptorPool pool = _descriptorPools.back();
        allocInfo.descriptorPool = pool;
        VkDescriptorSet descriptorSet = VK_NULL_HANDLE;
        VkResult result = vkAllocateDescriptorSets(device, &allocInfo, &descriptorSet);
        for (size_t i = 0; IsPoolFull(result) && i + 1 < _descriptorPools.size(); ++i) {
            pool = _descriptorPools[i];
            allocInfo.descriptorPool = pool;
            result = vkAllocateDescriptorSets(device, &allocInfo, &descriptorSet);
            if (result == VK_SUCCESS) {
                eastl::swap(_descriptorPools[i], _descriptorPools.back());
            }
        }
        // A fresh pool always has room for one set, so one retry is enough
        if (IsPoolFull(result)) {
            pool = CreateDescriptorPool(device);
            if (pool == VK_NULL_HANDLE) {
                return {};
            }
            allocInfo.descriptorPool = pool;
            result = vkAllocateDescriptorSets(device, &allocInfo, &descriptorSet);
        }
        if (!VulkanSucceeded(result, "vkAllocateDescriptorSets")) {
            return {};
        }

        VkWriteDescriptorSet write{};
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = descriptorSet;
        write.dstBinding = 0;
        write.dstArrayElement = 0;
        write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        write.descriptorCount = 1;
        write.pImageInfo = &image;

        vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);

        return {descriptorSet, pool};
    }

}  // namespace BECore
