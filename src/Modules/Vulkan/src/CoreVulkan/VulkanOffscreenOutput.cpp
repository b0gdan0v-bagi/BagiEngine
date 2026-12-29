#include "VulkanOffscreenOutput.h"

#include <BECore/Logger/LogEvent.h>
#include <CoreVulkan/Gpu/VulkanGpuRenderPasses.h>
#include <CoreVulkan/VulkanDevice.h>
#include <CoreVulkan/VulkanMemory.h>
#include <CoreVulkan/VulkanResult.h>

namespace BECore {

    bool VulkanOffscreenOutput::Initialize(const VulkanDevice& device, uint32_t width, uint32_t height) {
        if (width == 0 || height == 0) {
            LOG_ERROR("VulkanOffscreenOutput: the size {} x {} has no pixels", width, height);
            return false;
        }
        _extent = {width, height};
        return CreateImage(device) && CreateRenderPass(device.GetDevice()) && CreateFramebuffer(device.GetDevice());
    }

    void VulkanOffscreenOutput::Destroy(VkDevice device) {
        vkDestroyFramebuffer(device, _framebuffer, nullptr);
        vkDestroyRenderPass(device, _renderPass, nullptr);
        vkDestroyImageView(device, _imageView, nullptr);
        vkDestroyImage(device, _image, nullptr);
        vkFreeMemory(device, _imageMemory, nullptr);
        *this = {};
    }

    bool VulkanOffscreenOutput::CreateImage(const VulkanDevice& device) {
        const VulkanImageMemory made = CreateImageWithMemory(device, kFormat, _extent, 1, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
        if (made.image == VK_NULL_HANDLE) {
            return false;
        }
        _image = made.image;
        _imageMemory = made.memory;
        _imageView = CreateImageView2D(device.GetDevice(), _image, kFormat, VK_IMAGE_ASPECT_COLOR_BIT, 1);
        return _imageView != VK_NULL_HANDLE;
    }

    bool VulkanOffscreenOutput::CreateRenderPass(VkDevice device) {
        VulkanGpuPassKey key;
        key.colorFormat = kFormat;
        _renderPass = CreateVulkanRenderPass(device, key);
        return _renderPass != VK_NULL_HANDLE;
    }

    bool VulkanOffscreenOutput::CreateFramebuffer(VkDevice device) {
        VkFramebufferCreateInfo framebufferInfo{};
        framebufferInfo.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        framebufferInfo.renderPass = _renderPass;
        framebufferInfo.attachmentCount = 1;
        framebufferInfo.pAttachments = &_imageView;
        framebufferInfo.width = _extent.width;
        framebufferInfo.height = _extent.height;
        framebufferInfo.layers = 1;
        return VulkanSucceeded(vkCreateFramebuffer(device, &framebufferInfo, nullptr, &_framebuffer), "vkCreateFramebuffer");
    }

    void VulkanOffscreenOutput::RecordFrameBarrier(VkCommandBuffer cmd) const {
        VkMemoryBarrier barrier{};
        barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        barrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        // The destination stage is the source stage of the pass's dependency, so the layout transition of the pass comes after this too
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 1, &barrier, 0, nullptr, 0,
                             nullptr);
    }

}  // namespace BECore
