#include "VulkanTextureUpload.h"

#include <BECore/Renderer/MipChain.h>
#include <CoreVulkan/VulkanDevice.h>
#include <CoreVulkan/VulkanMemory.h>
#include <CoreVulkan/VulkanRendererBackend.h>
#include <CoreVulkan/VulkanResult.h>
#include <CoreVulkan/VulkanTexture.h>
#include <CoreVulkan/VulkanTexturePipeline.h>

namespace BECore {

    namespace {

        // A side of 32 bits halves at most this many times, level 0 included
        constexpr size_t kMaxMipLevels = 32;

        void TransitionImageLayout(VkCommandBuffer cmd, VkImage image, uint32_t levels, VkImageLayout oldLayout, VkImageLayout newLayout) {
            VkImageMemoryBarrier barrier{};
            barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            barrier.oldLayout = oldLayout;
            barrier.newLayout = newLayout;
            barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.image = image;
            barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            barrier.subresourceRange.baseMipLevel = 0;
            barrier.subresourceRange.levelCount = levels;
            barrier.subresourceRange.baseArrayLayer = 0;
            barrier.subresourceRange.layerCount = 1;

            VkPipelineStageFlags srcStage = 0;
            VkPipelineStageFlags dstStage = 0;

            if (oldLayout == VK_IMAGE_LAYOUT_UNDEFINED && newLayout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL) {
                barrier.srcAccessMask = 0;
                barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
                srcStage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
                dstStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
            } else if (oldLayout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL && newLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) {
                barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
                barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
                srcStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
                dstStage = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
            }

            vkCmdPipelineBarrier(cmd, srcStage, dstStage, 0, 0, nullptr, 0, nullptr, 1, &barrier);
        }

    }  // namespace

    IntrusivePtr<VulkanTexture> VulkanTextureUpload::Upload(VulkanRendererBackend& backend, PoolString path, const uint8_t* rgba, uint32_t width, uint32_t height, TextureMips mips,
                                                            TexelContent content) {
        BE_PROFILE_SCOPE("VulkanTextureUpload::Upload");
        auto texture = New<VulkanTexture>();

        const uint32_t texWidth = width;
        const uint32_t texHeight = height;
        // Built on the CPU and not by GPU blits, so both backends show the same levels (a blit cannot weight the colour by alpha)
        const MipChain chain(rgba, texWidth, texHeight, mips, content);
        const VkFormat format = content == TexelContent::Data ? VK_FORMAT_R8G8B8A8_UNORM : VK_FORMAT_R8G8B8A8_SRGB;
        const uint32_t levels = chain.GetLevelCount();
        const VkDeviceSize baseSize = MipChain::ChainBytes(texWidth, texHeight, 1);
        const VkDeviceSize chainSize = MipChain::ChainBytes(texWidth, texHeight, levels);

        VkDevice vkDevice = backend.GetVkDevice();
        const VulkanDevice& deviceObj = backend.GetVulkanDevice();
        VkCommandPool commandPool = backend.GetCommandPool();
        VulkanTexturePipeline& pipeline = backend.GetTexturePipeline();

        const Span<const std::byte> baseBytes{reinterpret_cast<const std::byte*>(rgba), static_cast<size_t>(baseSize)};
        const Span<const std::byte> mipBytes{reinterpret_cast<const std::byte*>(chain.GetPixels().data()), chain.GetPixels().size()};
        const VulkanBufferMemory staging = CreateStagingBuffer(deviceObj, baseBytes, mipBytes, chainSize);

        if (staging.buffer == VK_NULL_HANDLE) {
            LOG_ERROR("VulkanTextureUpload: failed to create staging buffer for '{}'", path.ToStringView());
            texture->SetFailed(path);
            return texture;
        }

        VkImageCreateInfo imageInfo{};
        imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        imageInfo.imageType = VK_IMAGE_TYPE_2D;
        imageInfo.format = format;
        imageInfo.extent = {texWidth, texHeight, 1};
        imageInfo.mipLevels = levels;
        imageInfo.arrayLayers = 1;
        imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
        imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
        imageInfo.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

        VkImage image = VK_NULL_HANDLE;
        if (vkCreateImage(vkDevice, &imageInfo, nullptr, &image) != VK_SUCCESS) {
            vkDestroyBuffer(vkDevice, staging.buffer, nullptr);
            vkFreeMemory(vkDevice, staging.memory, nullptr);
            LOG_ERROR("VulkanTextureUpload: failed to create VkImage for '{}'", path.ToStringView());
            texture->SetFailed(path);
            return texture;
        }

        VkMemoryRequirements memReqs{};
        vkGetImageMemoryRequirements(vkDevice, image, &memReqs);

        const uint32_t memType = deviceObj.FindMemoryType(memReqs.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (memType == UINT32_MAX) {
            vkDestroyImage(vkDevice, image, nullptr);
            vkDestroyBuffer(vkDevice, staging.buffer, nullptr);
            vkFreeMemory(vkDevice, staging.memory, nullptr);
            LOG_ERROR("VulkanTextureUpload: no suitable memory type for '{}'", path.ToStringView());
            texture->SetFailed(path);
            return texture;
        }

        VkMemoryAllocateInfo allocInfo{};
        allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        allocInfo.allocationSize = memReqs.size;
        allocInfo.memoryTypeIndex = memType;

        VkDeviceMemory imageMemory = VK_NULL_HANDLE;
        if (vkAllocateMemory(vkDevice, &allocInfo, nullptr, &imageMemory) != VK_SUCCESS) {
            vkDestroyImage(vkDevice, image, nullptr);
            vkDestroyBuffer(vkDevice, staging.buffer, nullptr);
            vkFreeMemory(vkDevice, staging.memory, nullptr);
            LOG_ERROR("VulkanTextureUpload: failed to allocate image memory for '{}'", path.ToStringView());
            texture->SetFailed(path);
            return texture;
        }
        if (!VulkanSucceeded(vkBindImageMemory(vkDevice, image, imageMemory, 0), "vkBindImageMemory")) {
            vkDestroyImage(vkDevice, image, nullptr);
            vkFreeMemory(vkDevice, imageMemory, nullptr);
            vkDestroyBuffer(vkDevice, staging.buffer, nullptr);
            vkFreeMemory(vkDevice, staging.memory, nullptr);
            LOG_ERROR("VulkanTextureUpload: failed to bind image memory for '{}'", path.ToStringView());
            texture->SetFailed(path);
            return texture;
        }

        bool copied = false;
        {
            VkCommandBuffer cmd = deviceObj.BeginSingleTimeCommands(commandPool);
            if (cmd == VK_NULL_HANDLE) {
                vkDestroyImage(vkDevice, image, nullptr);
                vkFreeMemory(vkDevice, imageMemory, nullptr);
                vkDestroyBuffer(vkDevice, staging.buffer, nullptr);
                vkFreeMemory(vkDevice, staging.memory, nullptr);
                texture->SetFailed(path);
                return texture;
            }

            TransitionImageLayout(cmd, image, levels, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);

            // The levels lie in the staging buffer one after another, each with its rows packed
            Array<VkBufferImageCopy, kMaxMipLevels> copyRegions{};
            for (uint32_t level = 0; level < levels; ++level) {
                VkBufferImageCopy& region = copyRegions[level];
                region.bufferOffset = MipChain::ChainBytes(texWidth, texHeight, level);
                region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
                region.imageSubresource.mipLevel = level;
                region.imageSubresource.layerCount = 1;
                region.imageExtent = {chain.GetWidth(level), chain.GetHeight(level), 1};
            }

            vkCmdCopyBufferToImage(cmd, staging.buffer, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, levels, copyRegions.data());

            TransitionImageLayout(cmd, image, levels, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);

            copied = deviceObj.EndSingleTimeCommands(commandPool, cmd);
        }

        vkDestroyBuffer(vkDevice, staging.buffer, nullptr);
        vkFreeMemory(vkDevice, staging.memory, nullptr);
        if (!copied) {
            vkDestroyImage(vkDevice, image, nullptr);
            vkFreeMemory(vkDevice, imageMemory, nullptr);
            LOG_ERROR("VulkanTextureUpload: failed to copy the pixels of '{}' to the GPU", path.ToStringView());
            texture->SetFailed(path);
            return texture;
        }

        VkImageViewCreateInfo viewInfo{};
        viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        viewInfo.image = image;
        viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
        viewInfo.format = format;
        viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        viewInfo.subresourceRange.baseMipLevel = 0;
        viewInfo.subresourceRange.levelCount = levels;
        viewInfo.subresourceRange.baseArrayLayer = 0;
        viewInfo.subresourceRange.layerCount = 1;

        VkImageView imageView = VK_NULL_HANDLE;
        if (vkCreateImageView(vkDevice, &viewInfo, nullptr, &imageView) != VK_SUCCESS) {
            vkDestroyImage(vkDevice, image, nullptr);
            vkFreeMemory(vkDevice, imageMemory, nullptr);
            LOG_ERROR("VulkanTextureUpload: failed to create image view for '{}'", path.ToStringView());
            texture->SetFailed(path);
            return texture;
        }

        const VulkanTexturePipeline::DescriptorAllocation allocation = pipeline.AllocateDescriptorSet(vkDevice, imageView);
        if (allocation.set == VK_NULL_HANDLE) {
            vkDestroyImageView(vkDevice, imageView, nullptr);
            vkDestroyImage(vkDevice, image, nullptr);
            vkFreeMemory(vkDevice, imageMemory, nullptr);
            texture->SetFailed(path);
            return texture;
        }

        texture->SetLoaded(path, backend.GetTexturePipeline(), vkDevice, allocation.pool, image, imageMemory, imageView, allocation.set, texWidth, texHeight, levels);
        for (uint32_t level = 0; level < levels; ++level) {
            backend.CountTextureUpload(chain.GetWidth(level), chain.GetHeight(level));
        }

        LOG_DEBUG("VulkanTextureUpload: uploaded texture '{}' ({}x{}, {} mip levels)", path.ToStringView(), texWidth, texHeight, levels);
        return texture;
    }

}  // namespace BECore
