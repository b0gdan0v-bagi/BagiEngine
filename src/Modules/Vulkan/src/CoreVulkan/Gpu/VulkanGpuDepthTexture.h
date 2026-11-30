#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/Gpu/IGpuDepthTexture.h>
#include <CoreVulkan/Gpu/VulkanRetireQueue.h>
#include <cstdint>
#include <vulkan/vulkan.h>

namespace BECore {

    class VulkanDevice;

    /// A depth attachment. The image is made in VK_IMAGE_LAYOUT_UNDEFINED, and the passes of VulkanGpuRenderPasses leave it in
    /// VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, the layout their Load starts from.
    class VulkanGpuDepthTexture final : public IGpuDepthTexture {
    public:
        static constexpr VkFormat kFormat = VK_FORMAT_D32_SFLOAT;

        VulkanGpuDepthTexture(uint32_t width, uint32_t height, VulkanRetireQueue& queue, const VulkanGpuHandles& handles) : _width(width), _height(height), _handles(queue, handles) {}

        /// Empty (logged) when a size is zero or more than the device draws into, the device has no such depth attachment or the backend fails
        [[nodiscard]] static IntrusivePtr<VulkanGpuDepthTexture> Create(const VulkanDevice& device, VulkanRetireQueue& queue, uint32_t width, uint32_t height);

        uint32_t GetWidth() const override {
            return _width;
        }
        uint32_t GetHeight() const override {
            return _height;
        }
        DepthFormat GetFormat() const override {
            return DepthFormat::Depth32Float;
        }
        /// Null once the owner of the queue is destroyed
        [[nodiscard]] VkImageView GetImageView() const {
            return _handles.Get().imageView;
        }

    private:
        uint32_t _width = 0;
        uint32_t _height = 0;
        VulkanOwnedHandles _handles;
    };

}  // namespace BECore
