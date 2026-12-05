#include "VulkanGpuDepthTexture.h"

#include <BECore/Logger/LogEvent.h>
#include <CoreVulkan/Gpu/VulkanGpuFramebuffers.h>
#include <CoreVulkan/VulkanDevice.h>
#include <CoreVulkan/VulkanTexturePipeline.h>

namespace BECore {

    namespace {

        bool DeviceTakes(VkPhysicalDevice device, uint32_t width, uint32_t height) {
            VkFormatProperties format{};
            vkGetPhysicalDeviceFormatProperties(device, VulkanGpuDepthTexture::kFormat, &format);
            VkPhysicalDeviceProperties properties{};
            vkGetPhysicalDeviceProperties(device, &properties);
            const VkPhysicalDeviceLimits& limits = properties.limits;
            constexpr VkFormatFeatureFlags kFeatures = VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
            return (format.optimalTilingFeatures & kFeatures) == kFeatures && width <= std::min(limits.maxImageDimension2D, limits.maxFramebufferWidth) &&
                   height <= std::min(limits.maxImageDimension2D, limits.maxFramebufferHeight);
        }

        // Fills @p handles step by step, so that the caller destroys what was made before a failure
        bool MakeDepthImage(const VulkanDevice& device, uint32_t width, uint32_t height, VulkanGpuHandles& handles) {
            const VkDevice vkDevice = device.GetDevice();

            VkImageCreateInfo imageInfo{};
            imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
            imageInfo.imageType = VK_IMAGE_TYPE_2D;
            imageInfo.format = VulkanGpuDepthTexture::kFormat;
            imageInfo.extent = {width, height, 1};
            imageInfo.mipLevels = 1;
            imageInfo.arrayLayers = 1;
            imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
            imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
            imageInfo.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
            imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
            imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            if (vkCreateImage(vkDevice, &imageInfo, nullptr, &handles.image) != VK_SUCCESS) {
                return false;
            }

            VkMemoryRequirements requirements{};
            vkGetImageMemoryRequirements(vkDevice, handles.image, &requirements);
            VkMemoryAllocateInfo allocInfo{};
            allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
            allocInfo.allocationSize = requirements.size;
            allocInfo.memoryTypeIndex = device.FindMemoryType(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            if (allocInfo.memoryTypeIndex == UINT32_MAX || vkAllocateMemory(vkDevice, &allocInfo, nullptr, &handles.memory) != VK_SUCCESS ||
                vkBindImageMemory(vkDevice, handles.image, handles.memory, 0) != VK_SUCCESS) {
                return false;
            }

            VkImageViewCreateInfo viewInfo{};
            viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            viewInfo.image = handles.image;
            viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
            viewInfo.format = VulkanGpuDepthTexture::kFormat;
            viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
            viewInfo.subresourceRange.levelCount = 1;
            viewInfo.subresourceRange.layerCount = 1;
            return vkCreateImageView(vkDevice, &viewInfo, nullptr, &handles.imageView) == VK_SUCCESS;
        }

    }  // namespace

    VulkanGpuDepthTexture::~VulkanGpuDepthTexture() {
        if (GetImageView() != VK_NULL_HANDLE) {
            _framebuffers->Drop(GetImageView());
        }
    }

    IntrusivePtr<VulkanGpuDepthTexture> VulkanGpuDepthTexture::Create(const VulkanDevice& device, const Sampling& sampling, VulkanRetireQueue& queue, VulkanGpuFramebuffers& framebuffers,
                                                                      uint32_t width, uint32_t height) {
        BE_PROFILE_SCOPE("VulkanGpuDepthTexture::Create");
        if (width == 0 || height == 0 || !DeviceTakes(device.GetPhysicalDevice(), width, height)) {
            LOG_ERROR("Vulkan: the device makes no depth texture of {} x {}", width, height);
            return {};
        }

        VulkanGpuHandles handles;
        bool made = MakeDepthImage(device, width, height, handles);
        if (made) {
            const VulkanTexturePipeline::DescriptorAllocation allocation = sampling.setPools->AllocateDescriptorSet(device.GetDevice(), {sampling.sampler, handles.imageView, kReadLayout});
            handles.descriptorSet = allocation.set;
            handles.descriptorPool = allocation.pool;
            made = allocation.set != VK_NULL_HANDLE;
        }
        if (!made) {
            handles.Destroy(device.GetDevice());
            LOG_ERROR("Vulkan: a depth texture of {} x {} could not be made", width, height);
            return {};
        }
        return New<VulkanGpuDepthTexture>(width, height, queue, framebuffers, handles);
    }

}  // namespace BECore
