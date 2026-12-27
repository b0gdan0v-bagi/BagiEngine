#include "VulkanSwapchain.h"

#include <BECore/Logger/LogEvent.h>
#include <BECore/Memory/MemTag.h>
#include <CoreVulkan/Gpu/VulkanGpuRenderPasses.h>
#include <CoreVulkan/VulkanDevice.h>
#include <CoreVulkan/VulkanResult.h>
#include <optional>

namespace BECore {

    bool VulkanSwapchain::Initialize(VulkanDevice& device, VkSurfaceKHR surface, int pixelWidth, int pixelHeight) {
        VkSurfaceCapabilitiesKHR caps{};
        if (!VulkanSucceeded(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(device.GetPhysicalDevice(), surface, &caps), "vkGetPhysicalDeviceSurfaceCapabilitiesKHR")) {
            return false;
        }
        if (VulkanSwapchainPolicy::IsZeroExtent(VulkanSwapchainPolicy::ChooseExtent(caps, pixelWidth, pixelHeight))) {
            // The render pass needs the format only, and the pipelines are built against it before there is a swapchain
            const Optional<VkSurfaceFormatKHR> surfaceFormat = ChooseSurfaceFormat(device, surface, std::nullopt);
            if (!surfaceFormat) {
                LOG_ERROR("Vulkan: the surface offers no formats");
                return false;
            }
            _chain.format = surfaceFormat->format;
            if (!CreateRenderPass(device)) {
                LOG_ERROR("Vulkan: Failed to create render pass");
                return false;
            }
            LOG_INFO("Vulkan: the surface has no size yet, the swapchain is made with the first frame that has one");
            return true;
        }

        bool retiredOld = false;
        if (!CreateSwapchain(device, surface, pixelWidth, pixelHeight, std::nullopt, VK_NULL_HANDLE, _chain, retiredOld)) {
            LOG_ERROR("Vulkan: Failed to create swapchain");
            return false;
        }
        if (!CreateImageViews(device, _chain)) {
            LOG_ERROR("Vulkan: Failed to create swapchain image views");
            return false;
        }
        if (!CreateRenderPass(device)) {
            LOG_ERROR("Vulkan: Failed to create render pass");
            return false;
        }
        if (!CreateFramebuffers(device, _chain)) {
            LOG_ERROR("Vulkan: Failed to create framebuffers");
            return false;
        }
        return true;
    }

    void VulkanSwapchain::Destroy(VulkanDevice& device) {
        // The framebuffers reference the render pass, so they go first
        DestroyChain(device, _chain);

        if (_renderPass != VK_NULL_HANDLE) {
            vkDestroyRenderPass(device.GetDevice(), _renderPass, nullptr);
            _renderPass = VK_NULL_HANDLE;
        }
    }

    void VulkanSwapchain::ReleaseSwapchain(VulkanDevice& device) {
        DestroyChain(device, _chain);
    }

    void VulkanSwapchain::DestroyChain(VulkanDevice& device, Chain& chain) {
        const VkDevice vkDevice = device.GetDevice();

        for (VkFramebuffer fb : chain.framebuffers) {
            vkDestroyFramebuffer(vkDevice, fb, nullptr);
        }
        chain.framebuffers.clear();

        for (VkImageView view : chain.imageViews) {
            vkDestroyImageView(vkDevice, view, nullptr);
        }
        chain.imageViews.clear();

        if (chain.swapchain != VK_NULL_HANDLE) {
            vkDestroySwapchainKHR(vkDevice, chain.swapchain, nullptr);
            chain.swapchain = VK_NULL_HANDLE;
        }

        chain.images.clear();
    }

    SwapchainRecreateResult VulkanSwapchain::Recreate(VulkanDevice& device, VkSurfaceKHR surface, int pixelWidth, int pixelHeight) {
        if (VulkanSwapchainPolicy::IsMinimized(pixelWidth, pixelHeight)) {
            return SwapchainRecreateResult::ZeroExtent;
        }

        // The surface may report a zero extent before the window's pixel size does (a window that is being minimized)
        VkSurfaceCapabilitiesKHR caps{};
        if (const VkResult queried = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(device.GetPhysicalDevice(), surface, &caps); queried != VK_SUCCESS) {
            const SwapchainRecreateResult failure = VulkanSwapchainPolicy::RecreateFailureOf(queried);
            // The caller logs a lost surface, once per streak
            if (failure == SwapchainRecreateResult::Failed) {
                LOG_ERROR("Vulkan: Failed to query the surface capabilities for the recreated swapchain, VkResult {}", static_cast<int>(queried));
            }
            return failure;
        }
        if (VulkanSwapchainPolicy::IsZeroExtent(VulkanSwapchainPolicy::ChooseExtent(caps, pixelWidth, pixelHeight))) {
            return SwapchainRecreateResult::ZeroExtent;
        }

        Chain next;
        bool retiredOld = false;
        bool made = CreateSwapchain(device, surface, pixelWidth, pixelHeight, _chain.format, _chain.swapchain, next, retiredOld);
        if (made && (!CreateImageViews(device, next) || !CreateFramebuffers(device, next))) {
            LOG_ERROR("Vulkan: Failed to create image views or framebuffers for the recreated swapchain");
            made = false;
        }
        if (!made) {
            DestroyChain(device, next);
            if (retiredOld) {
                DestroyChain(device, _chain);
            }
            return SwapchainRecreateResult::Failed;
        }

        // The new objects exist: now the old ones can go (the caller has waited for the device to be idle)
        DestroyChain(device, _chain);
        _chain = eastl::move(next);
        return SwapchainRecreateResult::Done;
    }

    VkResult VulkanSwapchain::AcquireNextImage(VulkanDevice& device, VkSemaphore imageAvailableSemaphore, uint32_t& outImageIndex) {
        BE_MEM_TAG(Driver);
        return vkAcquireNextImageKHR(device.GetDevice(), _chain.swapchain,
                                     UINT64_MAX,  // no timeout
                                     imageAvailableSemaphore, VK_NULL_HANDLE, &outImageIndex);
    }

    VkResult VulkanSwapchain::Present(VulkanDevice& device, VkSemaphore renderFinishedSemaphore, uint32_t imageIndex) {
        VkPresentInfoKHR presentInfo{};
        presentInfo.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
        presentInfo.waitSemaphoreCount = 1;
        presentInfo.pWaitSemaphores = &renderFinishedSemaphore;
        presentInfo.swapchainCount = 1;
        presentInfo.pSwapchains = &_chain.swapchain;
        presentInfo.pImageIndices = &imageIndex;

        BE_MEM_TAG(Driver);
        return vkQueuePresentKHR(device.GetPresentQueue(), &presentInfo);
    }

    bool VulkanSwapchain::CreateSwapchain(VulkanDevice& device, VkSurfaceKHR surface, int pixelWidth, int pixelHeight, Optional<VkFormat> keepFormat, VkSwapchainKHR oldSwapchain, Chain& out,
                                          bool& outRetiredOld) const {
        VkSurfaceCapabilitiesKHR caps{};
        if (!VulkanSucceeded(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(device.GetPhysicalDevice(), surface, &caps), "vkGetPhysicalDeviceSurfaceCapabilitiesKHR")) {
            return false;
        }

        const Optional<VkSurfaceFormatKHR> surfaceFormat = ChooseSurfaceFormat(device, surface, keepFormat);
        if (!surfaceFormat) {
            LOG_ERROR("Vulkan: the surface offers no formats");
            return false;
        }
        if (keepFormat && surfaceFormat->format != *keepFormat) {
            // The render pass and the pipelines were built for the old format and are not rebuilt
            LOG_ERROR("Vulkan: the surface no longer offers the swapchain format, cannot recreate the swapchain");
            return false;
        }
        const VkPresentModeKHR presentMode = ChoosePresentMode(device, surface);
        const VkExtent2D extent = VulkanSwapchainPolicy::ChooseExtent(caps, pixelWidth, pixelHeight);

        // Request one more image than the minimum to avoid waiting on the driver
        uint32_t imageCount = caps.minImageCount + 1;
        if (caps.maxImageCount > 0 && imageCount > caps.maxImageCount) {
            imageCount = caps.maxImageCount;
        }

        VkSwapchainCreateInfoKHR createInfo{};
        createInfo.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
        createInfo.surface = surface;
        createInfo.minImageCount = imageCount;
        createInfo.imageFormat = surfaceFormat->format;
        createInfo.imageColorSpace = surfaceFormat->colorSpace;
        createInfo.imageExtent = extent;
        createInfo.imageArrayLayers = 1;
        createInfo.imageUsage = VulkanSwapchainPolicy::ChooseImageUsage(caps.supportedUsageFlags);

        const auto& qf = device.GetQueueFamilies();
        if (qf.graphicsFamily != qf.presentFamily) {
            const uint32_t indices[] = {qf.graphicsFamily, qf.presentFamily};
            createInfo.imageSharingMode = VK_SHARING_MODE_CONCURRENT;
            createInfo.queueFamilyIndexCount = 2;
            createInfo.pQueueFamilyIndices = indices;
        } else {
            createInfo.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
        }

        createInfo.preTransform = caps.currentTransform;
        createInfo.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
        createInfo.presentMode = presentMode;
        createInfo.clipped = VK_TRUE;
        createInfo.oldSwapchain = oldSwapchain;

        outRetiredOld = oldSwapchain != VK_NULL_HANDLE;
        if (!VulkanSucceeded(vkCreateSwapchainKHR(device.GetDevice(), &createInfo, nullptr, &out.swapchain), "vkCreateSwapchainKHR")) {
            out.swapchain = VK_NULL_HANDLE;
            return false;
        }

        // Retrieve swapchain images (driver may allocate more than requested)
        uint32_t actualCount = 0;
        if (!VulkanSucceeded(vkGetSwapchainImagesKHR(device.GetDevice(), out.swapchain, &actualCount, nullptr), "vkGetSwapchainImagesKHR (count)")) {
            DestroyChain(device, out);
            return false;
        }
        out.images.resize(actualCount);
        if (!VulkanSucceeded(vkGetSwapchainImagesKHR(device.GetDevice(), out.swapchain, &actualCount, out.images.data()), "vkGetSwapchainImagesKHR")) {
            DestroyChain(device, out);
            return false;
        }

        LOG_INFO("Vulkan: swapchain {}x{}, present mode {}, {} images ({} requested)", extent.width, extent.height, VulkanSwapchainPolicy::PresentModeName(presentMode), actualCount, imageCount);

        out.format = surfaceFormat->format;
        out.usage = createInfo.imageUsage;
        out.extent = extent;
        return true;
    }

    bool VulkanSwapchain::CreateImageViews(VulkanDevice& device, Chain& chain) const {
        chain.imageViews.assign(chain.images.size(), VK_NULL_HANDLE);
        for (size_t i = 0; i < chain.images.size(); ++i) {
            VkImageViewCreateInfo viewInfo{};
            viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            viewInfo.image = chain.images[i];
            viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
            viewInfo.format = chain.format;

            viewInfo.components.r = VK_COMPONENT_SWIZZLE_IDENTITY;
            viewInfo.components.g = VK_COMPONENT_SWIZZLE_IDENTITY;
            viewInfo.components.b = VK_COMPONENT_SWIZZLE_IDENTITY;
            viewInfo.components.a = VK_COMPONENT_SWIZZLE_IDENTITY;

            viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            viewInfo.subresourceRange.baseMipLevel = 0;
            viewInfo.subresourceRange.levelCount = 1;
            viewInfo.subresourceRange.baseArrayLayer = 0;
            viewInfo.subresourceRange.layerCount = 1;

            if (vkCreateImageView(device.GetDevice(), &viewInfo, nullptr, &chain.imageViews[i]) != VK_SUCCESS) {
                return false;
            }
        }
        return true;
    }

    bool VulkanSwapchain::CreateRenderPass(VulkanDevice& device) {
        VulkanGpuPassKey key;
        key.colorFormat = _chain.format;
        key.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        _renderPass = CreateVulkanRenderPass(device.GetDevice(), key);
        return _renderPass != VK_NULL_HANDLE;
    }

    bool VulkanSwapchain::CreateFramebuffers(VulkanDevice& device, Chain& chain) const {
        chain.framebuffers.assign(chain.imageViews.size(), VK_NULL_HANDLE);
        for (size_t i = 0; i < chain.imageViews.size(); ++i) {
            VkFramebufferCreateInfo fbInfo{};
            fbInfo.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
            fbInfo.renderPass = _renderPass;
            fbInfo.attachmentCount = 1;
            fbInfo.pAttachments = &chain.imageViews[i];
            fbInfo.width = chain.extent.width;
            fbInfo.height = chain.extent.height;
            fbInfo.layers = 1;

            if (vkCreateFramebuffer(device.GetDevice(), &fbInfo, nullptr, &chain.framebuffers[i]) != VK_SUCCESS) {
                return false;
            }
        }
        return true;
    }

    Optional<VkSurfaceFormatKHR> VulkanSwapchain::ChooseSurfaceFormat(VulkanDevice& device, VkSurfaceKHR surface, Optional<VkFormat> keepFormat) const {
        // A failed query leaves the list empty: the caller's "the surface offers no formats" then applies
        uint32_t count = 0;
        Vector<VkSurfaceFormatKHR> formats;
        if (VulkanSucceeded(vkGetPhysicalDeviceSurfaceFormatsKHR(device.GetPhysicalDevice(), surface, &count, nullptr), "vkGetPhysicalDeviceSurfaceFormatsKHR (count)")) {
            formats.resize(count);
            if (!VulkanSucceeded(vkGetPhysicalDeviceSurfaceFormatsKHR(device.GetPhysicalDevice(), surface, &count, formats.data()), "vkGetPhysicalDeviceSurfaceFormatsKHR")) {
                formats.clear();
            }
        }

        return VulkanSwapchainPolicy::ChooseSurfaceFormat({formats.data(), formats.size()}, keepFormat);
    }

    VkPresentModeKHR VulkanSwapchain::ChoosePresentMode(VulkanDevice& device, VkSurfaceKHR surface) const {
        // A failed query leaves the list empty: the policy then falls back to FIFO, which every surface has
        uint32_t count = 0;
        Vector<VkPresentModeKHR> modes;
        if (VulkanSucceeded(vkGetPhysicalDeviceSurfacePresentModesKHR(device.GetPhysicalDevice(), surface, &count, nullptr), "vkGetPhysicalDeviceSurfacePresentModesKHR (count)")) {
            modes.resize(count);
            if (!VulkanSucceeded(vkGetPhysicalDeviceSurfacePresentModesKHR(device.GetPhysicalDevice(), surface, &count, modes.data()), "vkGetPhysicalDeviceSurfacePresentModesKHR")) {
                modes.clear();
            }
        }

        return VulkanSwapchainPolicy::ChoosePresentMode({modes.data(), modes.size()}, _uncapped);
    }

}  // namespace BECore
