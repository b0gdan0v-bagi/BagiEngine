#include "VulkanRenderTarget.h"

#include <BECore/Logger/LogEvent.h>
#include <CoreVulkan/Gpu/VulkanGpuRenderPasses.h>
#include <CoreVulkan/VulkanResult.h>

namespace BECore {

    namespace {

        constexpr VkClearColorValue kNewTargetColor{{0.0f, 0.0f, 0.0f, 1.0f}};

        // A floating ImGui window samples a target whether a frame has drawn into it or not (a minimized main window draws nothing), so the
        // image gets a content and the layout it is sampled in as it is made
        bool ClearNewTarget(const VulkanDevice& vulkanDevice, VkCommandPool commandPool, const VulkanGpuHandles& handles, VkExtent2D extent) {
            const VkCommandBuffer cmd = vulkanDevice.BeginSingleTimeCommands(commandPool);
            if (cmd == VK_NULL_HANDLE) {
                return false;
            }
            VkClearValue clearValue{};
            clearValue.color = kNewTargetColor;
            VkRenderPassBeginInfo info{};
            info.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
            info.renderPass = handles.renderPass;
            info.framebuffer = handles.framebuffer;
            info.renderArea = {{0, 0}, extent};
            info.clearValueCount = 1;
            info.pClearValues = &clearValue;
            vkCmdBeginRenderPass(cmd, &info, VK_SUBPASS_CONTENTS_INLINE);
            vkCmdEndRenderPass(cmd);
            return vulkanDevice.EndSingleTimeCommands(commandPool, cmd);
        }

        // False (logged) on a failed step; @p handles then holds what the steps before it made
        bool MakeTargetHandles(const VulkanDevice& vulkanDevice, VulkanTexturePipeline& texturePipeline, VkFormat format, uint32_t width, uint32_t height, VulkanGpuHandles& handles) {
            const VkDevice device = vulkanDevice.GetDevice();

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
            if (vkCreateImage(device, &imgInfo, nullptr, &handles.image) != VK_SUCCESS) {
                LOG_ERROR("VulkanRenderTarget: vkCreateImage failed");
                return false;
            }

            VkMemoryRequirements memReqs{};
            vkGetImageMemoryRequirements(device, handles.image, &memReqs);

            VkMemoryAllocateInfo allocInfo{};
            allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
            allocInfo.allocationSize = memReqs.size;
            allocInfo.memoryTypeIndex = vulkanDevice.FindMemoryType(memReqs.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            if (allocInfo.memoryTypeIndex == UINT32_MAX) {
                LOG_ERROR("VulkanRenderTarget: no suitable memory type");
                return false;
            }
            if (vkAllocateMemory(device, &allocInfo, nullptr, &handles.memory) != VK_SUCCESS) {
                LOG_ERROR("VulkanRenderTarget: vkAllocateMemory failed");
                return false;
            }
            if (!VulkanSucceeded(vkBindImageMemory(device, handles.image, handles.memory, 0), "vkBindImageMemory")) {
                return false;
            }

            VkImageViewCreateInfo viewInfo{};
            viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            viewInfo.image = handles.image;
            viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
            viewInfo.format = format;
            viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            viewInfo.subresourceRange.baseMipLevel = 0;
            viewInfo.subresourceRange.levelCount = 1;
            viewInfo.subresourceRange.baseArrayLayer = 0;
            viewInfo.subresourceRange.layerCount = 1;
            if (vkCreateImageView(device, &viewInfo, nullptr, &handles.imageView) != VK_SUCCESS) {
                LOG_ERROR("VulkanRenderTarget: vkCreateImageView failed");
                return false;
            }

            // Left ready to be sampled
            VulkanGpuPassKey passKey;
            passKey.colorFormat = format;
            passKey.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            handles.renderPass = CreateVulkanRenderPass(device, passKey);
            if (handles.renderPass == VK_NULL_HANDLE) {
                return false;
            }

            VkFramebufferCreateInfo fbInfo{};
            fbInfo.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
            fbInfo.renderPass = handles.renderPass;
            fbInfo.attachmentCount = 1;
            fbInfo.pAttachments = &handles.imageView;
            fbInfo.width = width;
            fbInfo.height = height;
            fbInfo.layers = 1;
            if (vkCreateFramebuffer(device, &fbInfo, nullptr, &handles.framebuffer) != VK_SUCCESS) {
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
            if (vkCreateSampler(device, &samplerInfo, nullptr, &handles.sampler) != VK_SUCCESS) {
                LOG_ERROR("VulkanRenderTarget: vkCreateSampler failed");
                return false;
            }

            const VulkanTexturePipeline::DescriptorAllocation allocation =
                texturePipeline.AllocateDescriptorSet(device, {handles.sampler, handles.imageView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
            handles.descriptorSet = allocation.set;
            handles.descriptorPool = allocation.pool;
            if (handles.descriptorSet == VK_NULL_HANDLE) {
                LOG_ERROR("VulkanRenderTarget: no descriptor set for the image");
                return false;
            }

            return true;
        }

    }  // namespace

    VulkanRenderTarget::~VulkanRenderTarget() {
        // The framebuffers the passes of the device made of the view go with it
        if (_gpuDevice) {
            _gpuDevice->GetResources().GetFramebuffers().Drop(GetImageView());
        }
    }

    bool VulkanRenderTarget::Initialize(const VulkanDevice& vulkanDevice, VkCommandPool commandPool, VulkanTexturePipeline& texturePipeline, VulkanRetireQueue& queue, ColorFormat colorFormat,
                                        VkFormat format, uint32_t width, uint32_t height, bool shownByImGui) {
        _device = vulkanDevice.GetDevice();
        _colorFormat = colorFormat;
        _format = format;
        _width = width;
        _height = height;
        _shownByImGui = shownByImGui;

        VulkanGpuHandles handles;
        if (!MakeTargetHandles(vulkanDevice, texturePipeline, format, width, height, handles) || !ClearNewTarget(vulkanDevice, commandPool, handles, {width, height})) {
            // No frame has used them
            handles.Destroy(_device);
            return false;
        }
        _handles = MakeUnique<VulkanOwnedHandles>(queue, handles);
        return true;
    }

}  // namespace BECore
