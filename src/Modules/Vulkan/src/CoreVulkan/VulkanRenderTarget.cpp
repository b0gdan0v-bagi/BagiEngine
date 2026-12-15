#include "VulkanRenderTarget.h"

#include <BECore/Logger/LogEvent.h>
#include <CoreVulkan/Gpu/VulkanGpuRenderPasses.h>
#include <CoreVulkan/VulkanResult.h>
#include <backends/imgui_impl_vulkan.h>

namespace BECore {

    VulkanRenderTarget::~VulkanRenderTarget() {
        if (_device == VK_NULL_HANDLE) {
            return;
        }

        vkDeviceWaitIdle(_device);

        if (_gpuDevice) {
            _gpuDevice->GetResources().GetFramebuffers().Drop(_imageView);
        }

        if (_imguiTexId) {
            ImGui_ImplVulkan_RemoveTexture(static_cast<VkDescriptorSet>(_imguiTexId));
            _imguiTexId = nullptr;
        }
        if (_descriptorSet != VK_NULL_HANDLE) {
            vkFreeDescriptorSets(_device, _descriptorPool, 1, &_descriptorSet);
        }
        if (_framebuffer != VK_NULL_HANDLE) {
            vkDestroyFramebuffer(_device, _framebuffer, nullptr);
        }
        if (_renderPass != VK_NULL_HANDLE) {
            vkDestroyRenderPass(_device, _renderPass, nullptr);
        }
        if (_sampler != VK_NULL_HANDLE) {
            vkDestroySampler(_device, _sampler, nullptr);
        }
        if (_imageView != VK_NULL_HANDLE) {
            vkDestroyImageView(_device, _imageView, nullptr);
        }
        if (_image != VK_NULL_HANDLE) {
            vkDestroyImage(_device, _image, nullptr);
        }
        if (_memory != VK_NULL_HANDLE) {
            vkFreeMemory(_device, _memory, nullptr);
        }
    }

    bool VulkanRenderTarget::Initialize(const VulkanDevice& vulkanDevice, VulkanTexturePipeline& texturePipeline, ColorFormat colorFormat, VkFormat format, uint32_t width, uint32_t height,
                                        bool registerWithImGui) {
        VkDevice device = vulkanDevice.GetDevice();
        _device = device;
        _colorFormat = colorFormat;
        _format = format;
        _width = width;
        _height = height;

        VkImageCreateInfo imgInfo{};
        imgInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        imgInfo.imageType = VK_IMAGE_TYPE_2D;
        imgInfo.format = format;
        imgInfo.extent = {width, height, 1};
        imgInfo.mipLevels = 1;
        imgInfo.arrayLayers = 1;
        imgInfo.samples = VK_SAMPLE_COUNT_1_BIT;
        imgInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
        // A transfer source, so that its pixels can be copied out
        imgInfo.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        imgInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        imgInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        if (vkCreateImage(device, &imgInfo, nullptr, &_image) != VK_SUCCESS) {
            LOG_ERROR("VulkanRenderTarget: vkCreateImage failed");
            return false;
        }

        VkMemoryRequirements memReqs{};
        vkGetImageMemoryRequirements(device, _image, &memReqs);

        VkMemoryAllocateInfo allocInfo{};
        allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        allocInfo.allocationSize = memReqs.size;
        allocInfo.memoryTypeIndex = vulkanDevice.FindMemoryType(memReqs.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (allocInfo.memoryTypeIndex == UINT32_MAX) {
            LOG_ERROR("VulkanRenderTarget: no suitable memory type");
            return false;
        }
        if (vkAllocateMemory(device, &allocInfo, nullptr, &_memory) != VK_SUCCESS) {
            LOG_ERROR("VulkanRenderTarget: vkAllocateMemory failed");
            return false;
        }
        // The destructor frees the image and the memory of a target that fails here
        if (!VulkanSucceeded(vkBindImageMemory(device, _image, _memory, 0), "vkBindImageMemory")) {
            return false;
        }

        VkImageViewCreateInfo viewInfo{};
        viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        viewInfo.image = _image;
        viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
        viewInfo.format = format;
        viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        viewInfo.subresourceRange.baseMipLevel = 0;
        viewInfo.subresourceRange.levelCount = 1;
        viewInfo.subresourceRange.baseArrayLayer = 0;
        viewInfo.subresourceRange.layerCount = 1;
        if (vkCreateImageView(device, &viewInfo, nullptr, &_imageView) != VK_SUCCESS) {
            LOG_ERROR("VulkanRenderTarget: vkCreateImageView failed");
            return false;
        }

        // Left ready to be sampled
        VulkanGpuPassKey passKey;
        passKey.colorFormat = format;
        passKey.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        _renderPass = CreateVulkanRenderPass(device, passKey);
        if (_renderPass == VK_NULL_HANDLE) {
            return false;
        }

        VkFramebufferCreateInfo fbInfo{};
        fbInfo.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        fbInfo.renderPass = _renderPass;
        fbInfo.attachmentCount = 1;
        fbInfo.pAttachments = &_imageView;
        fbInfo.width = width;
        fbInfo.height = height;
        fbInfo.layers = 1;
        if (vkCreateFramebuffer(device, &fbInfo, nullptr, &_framebuffer) != VK_SUCCESS) {
            LOG_ERROR("VulkanRenderTarget: vkCreateFramebuffer failed");
            return false;
        }

        VkSamplerCreateInfo samplerInfo{};
        samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        samplerInfo.magFilter = VK_FILTER_LINEAR;
        samplerInfo.minFilter = VK_FILTER_LINEAR;
        samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        if (vkCreateSampler(device, &samplerInfo, nullptr, &_sampler) != VK_SUCCESS) {
            LOG_ERROR("VulkanRenderTarget: vkCreateSampler failed");
            return false;
        }

        const VulkanTexturePipeline::DescriptorAllocation allocation = texturePipeline.AllocateDescriptorSet(device, {_sampler, _imageView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
        _descriptorSet = allocation.set;
        _descriptorPool = allocation.pool;
        if (_descriptorSet == VK_NULL_HANDLE) {
            LOG_ERROR("VulkanRenderTarget: no descriptor set for the image");
            return false;
        }

        if (!registerWithImGui) {
            return true;
        }
        _imguiTexId = ImGui_ImplVulkan_AddTexture(_sampler, _imageView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        if (!_imguiTexId) {
            LOG_ERROR("VulkanRenderTarget: ImGui_ImplVulkan_AddTexture failed");
            return false;
        }

        return true;
    }

}  // namespace BECore
