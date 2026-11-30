#pragma once

#include <cstdint>
#include <vulkan/vulkan.h>

namespace BECore {

    class VulkanDevice;

    /**
     * The back buffer of a backend without a window: one colour image with its view, render pass and framebuffer. The image can be copied from
     * (VulkanReadback).
     *
     * The render pass is one of CreateVulkanRenderPass(), as the swapchain's and VulkanRenderTarget's are, so a pipeline made against it draws
     * into a render target too. It leaves the image a colour attachment.
     */
    class VulkanOffscreenOutput {
    public:
        static constexpr VkFormat kFormat = VK_FORMAT_B8G8R8A8_SRGB;

        /// False (logged) when something could not be made; Destroy() then frees what was
        bool Initialize(const VulkanDevice& device, uint32_t width, uint32_t height);
        /// Nothing may be pending on the objects. Safe when nothing, or only a part, was made
        void Destroy(VkDevice device);

        /// Before the pass of a frame: the frames in flight share the one image, so its writes wait for the writes and the copy before them
        void RecordFrameBarrier(VkCommandBuffer cmd) const;

        VkRenderPass GetRenderPass() const {
            return _renderPass;
        }
        VkFramebuffer GetFramebuffer() const {
            return _framebuffer;
        }
        VkImage GetImage() const {
            return _image;
        }
        VkImageView GetImageView() const {
            return _imageView;
        }
        VkExtent2D GetExtent() const {
            return _extent;
        }

    private:
        bool CreateImage(const VulkanDevice& device);
        bool CreateRenderPass(VkDevice device);
        bool CreateFramebuffer(VkDevice device);

        VkExtent2D _extent = {};
        VkImage _image = VK_NULL_HANDLE;
        VkDeviceMemory _imageMemory = VK_NULL_HANDLE;
        VkImageView _imageView = VK_NULL_HANDLE;
        VkRenderPass _renderPass = VK_NULL_HANDLE;
        VkFramebuffer _framebuffer = VK_NULL_HANDLE;
    };

}  // namespace BECore
