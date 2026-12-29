#include "VulkanTextureUpload.h"

#include <BECore/Renderer/BlockImage.h>
#include <BECore/Renderer/Gpu/GpuValidation.h>
#include <BECore/Renderer/HdrImage.h>
#include <BECore/Renderer/MipChain.h>
#include <BECore/Utils/ScopeGuard.h>
#include <CoreVulkan/VulkanDevice.h>
#include <CoreVulkan/VulkanMemory.h>
#include <CoreVulkan/VulkanRendererBackend.h>
#include <CoreVulkan/VulkanResult.h>
#include <CoreVulkan/VulkanTexture.h>
#include <CoreVulkan/VulkanTexturePipeline.h>

namespace BECore {

    namespace {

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

    /// The levels of an image as the staging buffer holds them: one after another, each with its rows (of texels or of blocks) packed
    struct VulkanTextureUpload::Levels {
        VkFormat format = VK_FORMAT_UNDEFINED;
        uint32_t width = 0;  // of level 0, in texels
        uint32_t height = 0;
        uint32_t count = 0;
        Span<const std::byte> first;                          // the start of the buffer
        Span<const std::byte> rest;                           // what follows it
        Array<VkDeviceSize, MipChain::kMaxLevels> offsets{};  // where each level starts
        VkDeviceSize bytes = 0;                               // of all levels
    };

    IntrusivePtr<VulkanTexture> VulkanTextureUpload::MakeRefused(PoolString path, const String& reason) {
        LOG_ERROR("VulkanTextureUpload: '{}': {}", path.ToStringView(), reason);
        auto texture = New<VulkanTexture>();
        texture->SetFailed(path);
        return texture;
    }

    IntrusivePtr<VulkanTexture> VulkanTextureUpload::Upload(VulkanRendererBackend& backend, PoolString path, const uint8_t* rgba, const MipChain& chain, TexelContent content) {
        // Without a device the limit is 0, so nothing reaches the API after Destroy()
        const uint32_t maxSide = backend.GetVulkanDevice().GetMaxImageDimension2D();
        if (const GpuValidation valid = ValidateTexturePixels(rgba, chain.GetWidth(0), chain.GetHeight(0), maxSide); !valid) {
            return MakeRefused(path, valid.error());
        }

        // The levels come built on the CPU and not by GPU blits, so all backends show the same ones (a blit cannot weight the colour by alpha)
        Levels data;
        data.format = content == TexelContent::Data ? VK_FORMAT_R8G8B8A8_UNORM : VK_FORMAT_R8G8B8A8_SRGB;
        data.width = chain.GetWidth(0);
        data.height = chain.GetHeight(0);
        data.count = chain.GetLevelCount();
        data.first = {reinterpret_cast<const std::byte*>(rgba), static_cast<size_t>(MipChain::ChainBytes(data.width, data.height, 1))};
        data.rest = {reinterpret_cast<const std::byte*>(chain.GetPixels().data()), chain.GetPixels().size()};
        for (uint32_t level = 0; level < data.count; ++level) {
            data.offsets[level] = MipChain::ChainBytes(data.width, data.height, level);
        }
        data.bytes = MipChain::ChainBytes(data.width, data.height, data.count);

        IntrusivePtr<VulkanTexture> texture = UploadLevels(backend, path, data);
        if (texture->GetState() == ResourceState::Loaded) {
            for (uint32_t level = 0; level < data.count; ++level) {
                backend.CountTextureUpload(chain.GetWidth(level), chain.GetHeight(level));
            }
        }
        return texture;
    }

    IntrusivePtr<VulkanTexture> VulkanTextureUpload::Upload(VulkanRendererBackend& backend, PoolString path, const BlockImage& blocks) {
        const uint32_t maxSide = backend.GetVulkanDevice().GetMaxImageDimension2D();
        if (const GpuValidation valid = ValidateTexturePixels(blocks.blocks.data(), blocks.width, blocks.height, maxSide); !valid) {
            return MakeRefused(path, valid.error());
        }
        if (const std::expected<void, String> valid = ValidateBlockImage(blocks); !valid) {
            return MakeRefused(path, valid.error());
        }

        Levels data;
        data.format = VulkanDevice::ToBlockVkFormat(blocks.format);
        data.width = blocks.width;
        data.height = blocks.height;
        data.count = blocks.levelCount;
        data.first = {reinterpret_cast<const std::byte*>(blocks.blocks.data()), blocks.blocks.size()};
        for (uint32_t level = 0; level < data.count; ++level) {
            data.offsets[level] = BlockImage::ChainBytes(data.width, data.height, level);
        }
        data.bytes = blocks.blocks.size();

        IntrusivePtr<VulkanTexture> texture = UploadLevels(backend, path, data);
        if (texture->GetState() == ResourceState::Loaded) {
            for (uint32_t level = 0; level < data.count; ++level) {
                BlockImage::CountLevelUpload(backend, MipChain::LevelSide(data.width, level), MipChain::LevelSide(data.height, level));
            }
        }
        return texture;
    }

    IntrusivePtr<VulkanTexture> VulkanTextureUpload::Upload(VulkanRendererBackend& backend, PoolString path, const HdrImage& image) {
        Levels data;
        data.format = VK_FORMAT_R16G16B16A16_SFLOAT;
        data.width = image.width;
        data.height = image.height;
        data.count = image.levelCount;
        data.first = {reinterpret_cast<const std::byte*>(image.texels.data()), image.texels.size_bytes()};
        VkDeviceSize offset = 0;
        for (uint32_t level = 0; level < data.count; ++level) {
            data.offsets[level] = offset;
            offset += HdrImageTexelCount(HdrImageLevelSide(image.width, level), HdrImageLevelSide(image.height, level), 1) * kHdrImageTexelBytes;
        }
        data.bytes = offset;

        IntrusivePtr<VulkanTexture> texture = UploadLevels(backend, path, data);
        if (texture->GetState() == ResourceState::Loaded) {
            for (uint32_t level = 0; level < data.count; ++level) {
                backend.CountTextureUpload(HdrImageLevelSide(image.width, level), HdrImageLevelSide(image.height, level), kHdrImageTexelBytes);
            }
        }
        return texture;
    }

    IntrusivePtr<VulkanTexture> VulkanTextureUpload::UploadLevels(VulkanRendererBackend& backend, PoolString path, const Levels& data) {
        BE_PROFILE_SCOPE("VulkanTextureUpload::Upload");
        auto texture = New<VulkanTexture>();

        const uint32_t texWidth = data.width;
        const uint32_t texHeight = data.height;
        const VkFormat format = data.format;
        const uint32_t levels = data.count;

        VkDevice vkDevice = backend.GetVkDevice();
        const VulkanDevice& deviceObj = backend.GetVulkanDevice();
        VkCommandPool commandPool = backend.GetCommandPool();
        VulkanTexturePipeline& pipeline = backend.GetTexturePipeline();

        const VulkanBufferMemory staging = CreateStagingBuffer(deviceObj, data.first, data.rest, data.bytes);

        if (staging.buffer == VK_NULL_HANDLE) {
            LOG_ERROR("VulkanTextureUpload: failed to create staging buffer for '{}'", path.ToStringView());
            texture->SetFailed(path);
            return texture;
        }

        const ScopeGuard stagingGuard([&] {
            vkDestroyBuffer(vkDevice, staging.buffer, nullptr);
            vkFreeMemory(vkDevice, staging.memory, nullptr);
        });
        // What is made of the image goes on every way out but the last, where the texture takes it over
        bool taken = false;

        const VulkanImageMemory made =
            CreateImageWithMemory(deviceObj, format, {texWidth, texHeight}, levels, VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | deviceObj.GetSampledImageExtraUsage(format));
        const VkImage image = made.image;
        if (image == VK_NULL_HANDLE) {
            LOG_ERROR("VulkanTextureUpload: failed to create the image of '{}'", path.ToStringView());
            texture->SetFailed(path);
            return texture;
        }
        const ScopeGuard imageGuard([&] {
            if (!taken) {
                vkDestroyImage(vkDevice, image, nullptr);
                vkFreeMemory(vkDevice, made.memory, nullptr);
            }
        });

        bool copied = false;
        {
            VkCommandBuffer cmd = deviceObj.BeginSingleTimeCommands(commandPool);
            if (cmd == VK_NULL_HANDLE) {
                texture->SetFailed(path);
                return texture;
            }

            TransitionImageLayout(cmd, image, levels, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);

            // A row length of 0 packs by the extent, in blocks for a block format, whose level may be smaller than a block
            Array<VkBufferImageCopy, MipChain::kMaxLevels> copyRegions{};
            for (uint32_t level = 0; level < levels; ++level) {
                VkBufferImageCopy& region = copyRegions[level];
                region.bufferOffset = data.offsets[level];
                region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
                region.imageSubresource.mipLevel = level;
                region.imageSubresource.layerCount = 1;
                region.imageExtent = {MipChain::LevelSide(texWidth, level), MipChain::LevelSide(texHeight, level), 1};
            }

            vkCmdCopyBufferToImage(cmd, staging.buffer, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, levels, copyRegions.data());

            TransitionImageLayout(cmd, image, levels, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);

            copied = deviceObj.EndSingleTimeCommands(commandPool, cmd);
        }

        if (!copied) {
            LOG_ERROR("VulkanTextureUpload: failed to copy the pixels of '{}' to the GPU", path.ToStringView());
            texture->SetFailed(path);
            return texture;
        }

        const VkImageView imageView = CreateImageView2D(vkDevice, image, format, VK_IMAGE_ASPECT_COLOR_BIT, levels);
        if (imageView == VK_NULL_HANDLE) {
            LOG_ERROR("VulkanTextureUpload: failed to create image view for '{}'", path.ToStringView());
            texture->SetFailed(path);
            return texture;
        }

        const ScopeGuard viewGuard([&] {
            if (!taken) {
                vkDestroyImageView(vkDevice, imageView, nullptr);
            }
        });

        const VulkanTexturePipeline::DescriptorAllocation allocation = pipeline.AllocateDescriptorSet(vkDevice, imageView);
        if (allocation.set == VK_NULL_HANDLE) {
            texture->SetFailed(path);
            return texture;
        }

        const VulkanGpuHandles handles{.descriptorSet = allocation.set, .descriptorPool = allocation.pool, .imageView = imageView, .image = image, .memory = made.memory};
        texture->SetLoaded(path, pipeline, backend.GetRetireQueue(), vkDevice, handles, texWidth, texHeight, levels, data.bytes);
        taken = true;

        LOG_DEBUG("VulkanTextureUpload: uploaded texture '{}' ({}x{}, {} mip levels)", path.ToStringView(), texWidth, texHeight, levels);
        return texture;
    }

}  // namespace BECore
