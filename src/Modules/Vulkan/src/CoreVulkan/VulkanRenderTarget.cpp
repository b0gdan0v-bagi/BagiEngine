#include "VulkanRenderTarget.h"

#include <BECore/Logger/LogEvent.h>
#include <CoreVulkan/Gpu/VulkanGpuRenderPasses.h>
#include <CoreVulkan/VulkanMemory.h>
#include <CoreVulkan/VulkanResult.h>

namespace BECore {

    namespace {

        constexpr VkClearColorValue kNewTargetColor{{0.0f, 0.0f, 0.0f, 1.0f}};

        // A floating ImGui window samples a target whether a frame has drawn into it or not (a minimized main window draws nothing), so the
        // image gets a content and the layout it is sampled in as it is made. Nothing waits for the submit: the dependencies of the render
        // passes order what draws into the image or samples it afterwards, and the fence in @p handles keeps them alive until the clear has run
        bool SubmitClear(const VulkanDevice& vulkanDevice, VkCommandPool commandPool, VulkanGpuHandles& handles, VkExtent2D extent) {
            const VkDevice device = vulkanDevice.GetDevice();
            handles.commandPool = commandPool;
            handles.commandBuffer = vulkanDevice.BeginSingleTimeCommands(commandPool);
            if (handles.commandBuffer == VK_NULL_HANDLE) {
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
            vkCmdBeginRenderPass(handles.commandBuffer, &info, VK_SUBPASS_CONTENTS_INLINE);
            vkCmdEndRenderPass(handles.commandBuffer);
            if (!VulkanSucceeded(vkEndCommandBuffer(handles.commandBuffer), "vkEndCommandBuffer")) {
                return false;
            }

            VkFenceCreateInfo fenceInfo{};
            fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
            if (!VulkanSucceeded(vkCreateFence(device, &fenceInfo, nullptr, &handles.fence), "vkCreateFence")) {
                return false;
            }
            VkSubmitInfo submitInfo{};
            submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
            submitInfo.commandBufferCount = 1;
            submitInfo.pCommandBuffers = &handles.commandBuffer;
            return VulkanSucceeded(vkQueueSubmit(vulkanDevice.GetGraphicsQueue(), 1, &submitInfo, handles.fence), "vkQueueSubmit");
        }

        // False (logged) on a failed step; @p handles then holds what the steps before it made
        bool MakeTargetHandles(const VulkanDevice& vulkanDevice, VulkanTexturePipeline& texturePipeline, VkFormat format, uint32_t width, uint32_t height, VulkanGpuHandles& handles) {
            const VkDevice device = vulkanDevice.GetDevice();

            // A transfer source, so that its pixels can be copied out
            constexpr VkImageUsageFlags kUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
            const VulkanImageMemory made = CreateImageWithMemory(vulkanDevice, format, {width, height}, 1, kUsage);
            handles.image = made.image;
            handles.memory = made.memory;
            if (handles.image != VK_NULL_HANDLE) {
                handles.imageView = CreateImageView2D(device, handles.image, format, VK_IMAGE_ASPECT_COLOR_BIT, 1);
            }
            if (handles.imageView == VK_NULL_HANDLE) {
                LOG_ERROR("VulkanRenderTarget: the image of {} x {} could not be made", width, height);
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

    bool VulkanRenderTarget::Initialize(const VulkanDevice& vulkanDevice, VkCommandPool clearPool, VulkanTexturePipeline& texturePipeline, VulkanRetireQueue& queue, ColorFormat colorFormat,
                                        VkFormat format, uint32_t width, uint32_t height, bool shownByImGui) {
        _device = vulkanDevice.GetDevice();
        _colorFormat = colorFormat;
        _format = format;
        _width = width;
        _height = height;
        _shownByImGui = shownByImGui;

        VulkanGpuHandles handles;
        if (!MakeTargetHandles(vulkanDevice, texturePipeline, format, width, height, handles) || (clearPool != VK_NULL_HANDLE && !SubmitClear(vulkanDevice, clearPool, handles, {width, height}))) {
            // Nothing the GPU was given uses them
            handles.Destroy(_device);
            return false;
        }
        _handles = MakeUnique<VulkanOwnedHandles>(queue, handles);
        return true;
    }

}  // namespace BECore
