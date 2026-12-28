#pragma once

#include <CoreVulkan/VulkanSwapchainPolicy.h>
#include <EASTL/vector.h>
#include <optional>
#include <vulkan/vulkan.h>

namespace BECore {

    class VulkanDevice;

    using VulkanSwapchainPolicy::SwapchainRecreateResult;

    /**
     * Manages swapchain, image views, render pass, and framebuffers.
     * The render pass is created once in Initialize() and kept by Recreate(): the pipelines (and ImGui's) were built
     * against it, so a recreated swapchain must have the same image format. The decisions (result classification,
     * extent, format) are pure functions in VulkanSwapchainPolicy.h.
     */
    class VulkanSwapchain {
    public:
        VulkanSwapchain() = default;
        ~VulkanSwapchain() = default;

        /// Do not wait for the display (IMMEDIATE when the surface offers it); read by the next Initialize() and Recreate()
        void SetUncapped(bool uncapped) {
            _uncapped = uncapped;
        }

        /// A surface whose extent is zero (a window that starts minimized) gets the render pass and the format but no
        /// swapchain: GetSwapchain() is null and GetImageCount() is 0 until a Recreate() is Done
        bool Initialize(VulkanDevice& device, VkSurfaceKHR surface, int pixelWidth, int pixelHeight);
        void Destroy(VulkanDevice& device);

        /// Destroys the swapchain with its views and framebuffers and keeps the render pass and the format, so that
        /// Recreate() can follow, on another surface too. The device is idle
        void ReleaseSwapchain(VulkanDevice& device);

        /// Rebuilds the swapchain for a size in pixels from the old one (oldSwapchain), keeping the render pass; the old objects go
        /// only after the new ones exist. The caller calls vkDeviceWaitIdle first (frames in flight may still use them).
        /// vkCreateSwapchainKHR retires the old swapchain even when it fails, and a retired handle may not be passed again, so
        /// a failure from that call on destroys the old objects too; an earlier one leaves everything untouched.
        SwapchainRecreateResult Recreate(VulkanDevice& device, VkSurfaceKHR surface, int pixelWidth, int pixelHeight);

        /// Acquire the next swapchain image index; VulkanSwapchainPolicy::ClassifyResult() says what the result means.
        /// Out of date: recreate; the semaphore is not signaled then. Suboptimal: the image is valid and the semaphore
        /// signaled, so the frame must go on.
        VkResult AcquireNextImage(VulkanDevice& device, VkSemaphore imageAvailableSemaphore, uint32_t& outImageIndex);

        /// Present the rendered image
        VkResult Present(VulkanDevice& device, VkSemaphore renderFinishedSemaphore, uint32_t imageIndex);

        VkSwapchainKHR GetSwapchain() const {
            return _chain.swapchain;
        }
        VkRenderPass GetRenderPass() const {
            return _renderPass;
        }
        VkFramebuffer GetFramebuffer(uint32_t index) const {
            return _chain.framebuffers[index];
        }
        VkImage GetImage(uint32_t index) const {
            return _chain.images[index];
        }
        VkImageView GetImageView(uint32_t index) const {
            return _chain.imageViews[index];
        }
        VkExtent2D GetExtent() const {
            return _chain.extent;
        }
        VkFormat GetImageFormat() const {
            return _chain.format;
        }
        /// What the images were made for: a colour attachment, and the source of a copy where the surface allows it
        VkImageUsageFlags GetImageUsage() const {
            return _chain.usage;
        }
        uint32_t GetImageCount() const {
            return static_cast<uint32_t>(_chain.images.size());
        }

    private:
        /// What a swapchain owns apart from the render pass
        struct Chain {
            VkSwapchainKHR swapchain = VK_NULL_HANDLE;
            VkFormat format = VK_FORMAT_UNDEFINED;
            VkImageUsageFlags usage = 0;
            VkExtent2D extent = {};
            Vector<VkImage> images;
            Vector<VkImageView> imageViews;
            Vector<VkFramebuffer> framebuffers;
        };

        // outRetiredOld becomes true once oldSwapchain was handed to vkCreateSwapchainKHR
        bool CreateSwapchain(VulkanDevice& device, VkSurfaceKHR surface, int pixelWidth, int pixelHeight, Optional<VkFormat> keepFormat, VkSwapchainKHR oldSwapchain, Chain& out,
                             bool& outRetiredOld) const;
        bool CreateImageViews(VulkanDevice& device, Chain& chain) const;
        bool CreateRenderPass(VulkanDevice& device);
        bool CreateFramebuffers(VulkanDevice& device, Chain& chain) const;
        static void DestroyChain(VulkanDevice& device, Chain& chain);

        Optional<VkSurfaceFormatKHR> ChooseSurfaceFormat(VulkanDevice& device, VkSurfaceKHR surface, Optional<VkFormat> keepFormat) const;
        VkPresentModeKHR ChoosePresentMode(VulkanDevice& device, VkSurfaceKHR surface) const;

        bool _uncapped = false;
        VkRenderPass _renderPass = VK_NULL_HANDLE;
        Chain _chain;
    };

}  // namespace BECore
