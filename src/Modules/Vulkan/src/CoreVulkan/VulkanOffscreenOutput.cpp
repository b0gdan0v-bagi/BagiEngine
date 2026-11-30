#include "VulkanOffscreenOutput.h"

#include <BECore/Logger/LogEvent.h>
#include <CoreVulkan/VulkanDevice.h>

namespace BECore {

    namespace {

        constexpr size_t kBytesPerPixel = 4;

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
        return CreateImage(device) && CreateRenderPass(device.GetDevice()) && CreateFramebuffer(device.GetDevice()) && CreateReadbackBuffer(device);
    }

    void VulkanOffscreenOutput::Destroy(VkDevice device) {
        if (_mapped != nullptr) {
            vkUnmapMemory(device, _readbackMemory);
        }
        vkDestroyBuffer(device, _readback, nullptr);
        vkFreeMemory(device, _readbackMemory, nullptr);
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
        VkAttachmentDescription attachment{};
        attachment.format = kFormat;
        attachment.samples = VK_SAMPLE_COUNT_1_BIT;
        attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        attachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        attachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        attachment.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

        VkAttachmentReference colorRef{};
        colorRef.attachment = 0;
        colorRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

        VkSubpassDescription subpass{};
        subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        subpass.colorAttachmentCount = 1;
        subpass.pColorAttachments = &colorRef;

        VkSubpassDependency dependency{};
        dependency.srcSubpass = VK_SUBPASS_EXTERNAL;
        dependency.dstSubpass = 0;
        dependency.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dependency.srcAccessMask = 0;
        dependency.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dependency.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;

        VkRenderPassCreateInfo passInfo{};
        passInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        passInfo.attachmentCount = 1;
        passInfo.pAttachments = &attachment;
        passInfo.subpassCount = 1;
        passInfo.pSubpasses = &subpass;
        passInfo.dependencyCount = 1;
        passInfo.pDependencies = &dependency;
        return Made(vkCreateRenderPass(device, &passInfo, nullptr, &_renderPass), "vkCreateRenderPass");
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

    bool VulkanOffscreenOutput::CreateReadbackBuffer(const VulkanDevice& device) {
        const VkDeviceSize size = static_cast<VkDeviceSize>(_extent.width) * _extent.height * kBytesPerPixel;
        VkBufferCreateInfo bufferInfo{};
        bufferInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        bufferInfo.size = size;
        bufferInfo.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (!Made(vkCreateBuffer(device.GetDevice(), &bufferInfo, nullptr, &_readback), "vkCreateBuffer")) {
            return false;
        }

        VkMemoryRequirements requirements{};
        vkGetBufferMemoryRequirements(device.GetDevice(), _readback, &requirements);
        constexpr VkMemoryPropertyFlags kProperties = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        return Allocate(device, requirements, kProperties, _readbackMemory) && Made(vkBindBufferMemory(device.GetDevice(), _readback, _readbackMemory, 0), "vkBindBufferMemory") &&
               Made(vkMapMemory(device.GetDevice(), _readbackMemory, 0, size, 0, &_mapped), "vkMapMemory");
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

    void VulkanOffscreenOutput::RecordReadback(VkCommandBuffer cmd) const {
        VkImageMemoryBarrier toSource{};
        toSource.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        toSource.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        toSource.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        toSource.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toSource.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toSource.image = _image;
        toSource.subresourceRange = ColorRange();
        toSource.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        toSource.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toSource);

        VkBufferImageCopy region{};
        region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        region.imageSubresource.layerCount = 1;
        region.imageExtent = {_extent.width, _extent.height, 1};
        vkCmdCopyImageToBuffer(cmd, _image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, _readback, 1, &region);

        // A signaled fence alone does not make the copy visible to the host
        VkBufferMemoryBarrier toHost{};
        toHost.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
        toHost.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        toHost.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
        toHost.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toHost.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toHost.buffer = _readback;
        toHost.size = VK_WHOLE_SIZE;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 0, nullptr, 1, &toHost, 0, nullptr);
    }

    PixelBuffer VulkanOffscreenOutput::ReadPixels() const {
        PixelBuffer image;
        image.width = _extent.width;
        image.height = _extent.height;
        image.rgba.resize(static_cast<size_t>(_extent.width) * _extent.height * kBytesPerPixel);
        // The image is blue first (kFormat), a PixelBuffer red first
        const auto* bgra = static_cast<const uint8_t*>(_mapped);
        for (size_t i = 0; i < image.rgba.size(); i += kBytesPerPixel) {
            image.rgba[i] = bgra[i + 2];
            image.rgba[i + 1] = bgra[i + 1];
            image.rgba[i + 2] = bgra[i];
            image.rgba[i + 3] = bgra[i + 3];
        }
        return image;
    }

}  // namespace BECore
