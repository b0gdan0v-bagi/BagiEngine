#include "VulkanReadback.h"

#include <BECore/Logger/LogEvent.h>
#include <CoreVulkan/VulkanDevice.h>

namespace BECore {

    namespace {

        constexpr size_t kBytesPerPixel = 4;
        constexpr uint8_t kOpaqueAlpha = 255;

        VkImageMemoryBarrier MakeLayoutBarrier(VkImage image, VkImageLayout from, VkImageLayout to) {
            VkImageMemoryBarrier barrier{};
            barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            barrier.oldLayout = from;
            barrier.newLayout = to;
            barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.image = image;
            barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            barrier.subresourceRange.levelCount = 1;
            barrier.subresourceRange.layerCount = 1;
            return barrier;
        }

    }  // namespace

    bool VulkanReadback::RecordCopy(const VulkanDevice& device, VkCommandBuffer cmd, VkImage image, VkExtent2D extent, VkImageLayout layout) {
        if (!Resize(device, extent)) {
            return false;
        }

        // The colour output stage is one of the dependency after a render pass, so the layout change of the pass comes before this one. A
        // render target may have been sampled since (ImGui::Image), which the change here must not overtake
        VkImageMemoryBarrier toSource = MakeLayoutBarrier(image, layout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        toSource.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        toSource.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toSource);

        VkBufferImageCopy region{};
        region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        region.imageSubresource.layerCount = 1;
        region.imageExtent = {extent.width, extent.height, 1};
        vkCmdCopyImageToBuffer(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, _buffer.buffer, 1, &region);

        // Whatever comes next, the present, the pass of the next frame or a sample of a target, waits for the change back
        VkImageMemoryBarrier back = MakeLayoutBarrier(image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, layout);
        back.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &back);

        // A signaled fence alone does not make the copy visible to the host
        VkBufferMemoryBarrier toHost{};
        toHost.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
        toHost.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        toHost.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
        toHost.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toHost.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toHost.buffer = _buffer.buffer;
        toHost.size = VK_WHOLE_SIZE;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 0, nullptr, 1, &toHost, 0, nullptr);
        return true;
    }

    PixelBuffer VulkanReadback::ReadPixels(VulkanSwapchainPolicy::CaptureOrder order, bool opaque) const {
        PixelBuffer image;
        image.width = _extent.width;
        image.height = _extent.height;
        image.rgba.resize(static_cast<size_t>(_extent.width) * _extent.height * kBytesPerPixel);

        // A PixelBuffer is red first
        const size_t red = order == VulkanSwapchainPolicy::CaptureOrder::Bgra ? 2 : 0;
        const size_t blue = 2 - red;
        const auto* source = static_cast<const uint8_t*>(_mapped);
        for (size_t i = 0; i < image.rgba.size(); i += kBytesPerPixel) {
            image.rgba[i] = source[i + red];
            image.rgba[i + 1] = source[i + 1];
            image.rgba[i + 2] = source[i + blue];
            image.rgba[i + 3] = opaque ? kOpaqueAlpha : source[i + 3];
        }
        return image;
    }

    void VulkanReadback::Destroy(VkDevice device) {
        if (_mapped != nullptr) {
            vkUnmapMemory(device, _buffer.memory);
        }
        vkDestroyBuffer(device, _buffer.buffer, nullptr);
        vkFreeMemory(device, _buffer.memory, nullptr);
        *this = {};
    }

    bool VulkanReadback::Resize(const VulkanDevice& device, VkExtent2D extent) {
        if (_mapped != nullptr && _extent.width == extent.width && _extent.height == extent.height) {
            return true;
        }
        if (_mapped != nullptr) {
            // The submit of a copy that was given up on may still write the old buffer
            vkDeviceWaitIdle(device.GetDevice());
            Destroy(device.GetDevice());
        }

        const VkDeviceSize size = static_cast<VkDeviceSize>(extent.width) * extent.height * kBytesPerPixel;
        _buffer = CreateBufferWithMemory(device, size, VK_BUFFER_USAGE_TRANSFER_DST_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        if (_buffer.buffer == VK_NULL_HANDLE || vkMapMemory(device.GetDevice(), _buffer.memory, 0, size, 0, &_mapped) != VK_SUCCESS) {
            LOG_ERROR("VulkanReadback: no buffer of {} x {} pixels", extent.width, extent.height);
            Destroy(device.GetDevice());
            return false;
        }
        _extent = extent;
        return true;
    }

}  // namespace BECore
