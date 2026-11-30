#pragma once

#include <BECore/Renderer/IRenderer.h>
#include <cstdint>
#include <vulkan/vulkan.h>

namespace BECore {

    class VulkanDevice;

    /**
     * The back buffer of a backend without a window: one colour image with its view, render pass and framebuffer, and a host-visible buffer the
     * image is copied into to be read back.
     *
     * The render pass is one of CreateVulkanRenderPass(), as the swapchain's and VulkanRenderTarget's are, so a pipeline made against it draws
     * into a render target too. It leaves the image a colour attachment, the layout RecordReadback() starts from.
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
        /// After the pass of a frame: copies the image into the readback buffer
        void RecordReadback(VkCommandBuffer cmd) const;
        /// What the last RecordReadback() copied; only after the fence of its submit has been waited on
        [[nodiscard]] PixelBuffer ReadPixels() const;

        VkRenderPass GetRenderPass() const {
            return _renderPass;
        }
        VkFramebuffer GetFramebuffer() const {
            return _framebuffer;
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
        bool CreateReadbackBuffer(const VulkanDevice& device);

        VkExtent2D _extent = {};
        VkImage _image = VK_NULL_HANDLE;
        VkDeviceMemory _imageMemory = VK_NULL_HANDLE;
        VkImageView _imageView = VK_NULL_HANDLE;
        VkRenderPass _renderPass = VK_NULL_HANDLE;
        VkFramebuffer _framebuffer = VK_NULL_HANDLE;
        VkBuffer _readback = VK_NULL_HANDLE;
        VkDeviceMemory _readbackMemory = VK_NULL_HANDLE;
        // The readback memory, mapped for as long as it lives (host-coherent)
        void* _mapped = nullptr;
    };

}  // namespace BECore
