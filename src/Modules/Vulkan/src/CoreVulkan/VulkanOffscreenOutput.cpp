#include "VulkanOffscreenOutput.h"

#include <BECore/Logger/LogEvent.h>
#include <CoreVulkan/Gpu/VulkanGpuRenderPasses.h>
#include <CoreVulkan/VulkanDevice.h>

namespace BECore {

    namespace {

        bool Made(VkResult result, StringView what) {
            if (result != VK_SUCCESS) {
                LOG_ERROR("VulkanOffscreenOutput: {} failed with VkResult {}", what, static_cast<int>(result));
                return false;
            }
            return true;
        }

        // Memory of the wanted kind for the requirements of an image or a buffer
        bool Allocate(const VulkanDevice& device, const VkMemoryRequirements& requirements, VkMemoryPropertyFlags properties, VkDeviceMemory& memory) {
            VkMemoryAllocateInfo allocInfo{};
            allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
            allocInfo.allocationSize = requirements.size;
            allocInfo.memoryTypeIndex = device.FindMemoryType(requirements.memoryTypeBits, properties);
            if (allocInfo.memoryTypeIndex == UINT32_MAX) {
                LOG_ERROR("VulkanOffscreenOutput: no suitable memory type");
                return false;
            }
            return Made(vkAllocateMemory(device.GetDevice(), &allocInfo, nullptr, &memory), "vkAllocateMemory");
        }

        VkImageSubresourceRange ColorRange() {
            VkImageSubresourceRange range{};
            range.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            range.levelCount = 1;
            range.layerCount = 1;
            return range;
        }

    }  // namespace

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
        VkImageCreateInfo imageInfo{};
        imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        imageInfo.imageType = VK_IMAGE_TYPE_2D;
        imageInfo.format = kFormat;
        imageInfo.extent = {_extent.width, _extent.height, 1};
        imageInfo.mipLevels = 1;
        imageInfo.arrayLayers = 1;
        imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
        imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
        imageInfo.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        if (!Made(vkCreateImage(device.GetDevice(), &imageInfo, nullptr, &_image), "vkCreateImage")) {
            return false;
        }

        VkMemoryRequirements requirements{};
        vkGetImageMemoryRequirements(device.GetDevice(), _image, &requirements);
        if (!Allocate(device, requirements, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, _imageMemory) || !Made(vkBindImageMemory(device.GetDevice(), _image, _imageMemory, 0), "vkBindImageMemory")) {
            return false;
        }

        VkImageViewCreateInfo viewInfo{};
        viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        viewInfo.image = _image;
        viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
        viewInfo.format = kFormat;
        viewInfo.subresourceRange = ColorRange();
        return Made(vkCreateImageView(device.GetDevice(), &viewInfo, nullptr, &_imageView), "vkCreateImageView");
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
        return Made(vkCreateFramebuffer(device, &framebufferInfo, nullptr, &_framebuffer), "vkCreateFramebuffer");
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
