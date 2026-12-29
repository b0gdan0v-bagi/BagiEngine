#include "VulkanGpuDepthTexture.h"

#include <BECore/Logger/LogEvent.h>
#include <CoreVulkan/Gpu/VulkanGpuFramebuffers.h>
#include <CoreVulkan/VulkanDevice.h>
#include <CoreVulkan/VulkanMemory.h>
#include <CoreVulkan/VulkanTexturePipeline.h>

namespace BECore {

    namespace {

        bool SamplesDepth(VkPhysicalDevice device) {
            VkFormatProperties format{};
            vkGetPhysicalDeviceFormatProperties(device, VulkanGpuDepthTexture::kFormat, &format);
            constexpr VkFormatFeatureFlags kFeatures = VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
            return (format.optimalTilingFeatures & kFeatures) == kFeatures;
        }

        // Fills @p handles step by step, so that the caller destroys what was made before a failure
        bool MakeDepthImage(const VulkanDevice& device, uint32_t width, uint32_t height, VulkanGpuHandles& handles) {
            constexpr VkImageUsageFlags kUsage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
            const VulkanImageMemory made = CreateImageWithMemory(device, VulkanGpuDepthTexture::kFormat, {width, height}, 1, kUsage);
            if (made.image == VK_NULL_HANDLE) {
                return false;
            }
            handles.image = made.image;
            handles.memory = made.memory;
            handles.imageView = CreateImageView2D(device.GetDevice(), made.image, VulkanGpuDepthTexture::kFormat, VK_IMAGE_ASPECT_DEPTH_BIT, 1);
            return handles.imageView != VK_NULL_HANDLE;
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
        if (!device.TakesAttachment(width, height) || !SamplesDepth(device.GetPhysicalDevice())) {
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
