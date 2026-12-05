#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/Gpu/IGpuDepthTexture.h>
#include <CoreVulkan/Gpu/VulkanRetireQueue.h>
#include <cstdint>
#include <vulkan/vulkan.h>

namespace BECore {

    class VulkanDevice;
    class VulkanGpuFramebuffers;
    class VulkanTexturePipeline;

    /// A depth attachment that later passes sample. The image is made in VK_IMAGE_LAYOUT_UNDEFINED, and the passes of VulkanGpuRenderPasses
    /// leave it in kReadLayout, which a sample reads and their Load starts from: a pass may load or sample it only when IsWritten().
    class VulkanGpuDepthTexture final : public IGpuDepthTexture {
    public:
        static constexpr VkFormat kFormat = VK_FORMAT_D32_SFLOAT;
        static constexpr VkImageLayout kReadLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;

        /// What the descriptor set of a depth texture is made of; both outlive the retire queue's objects
        struct Sampling {
            VulkanTexturePipeline* setPools = nullptr;  ///< its set layout and pools
            VkSampler sampler = VK_NULL_HANDLE;
        };

        VulkanGpuDepthTexture(uint32_t width, uint32_t height, VulkanRetireQueue& queue, VulkanGpuFramebuffers& framebuffers, const VulkanGpuHandles& handles)
            : _width(width), _height(height), _framebuffers(&framebuffers), _handles(queue, handles) {}
        /// Retires the framebuffers that use the image
        ~VulkanGpuDepthTexture() override;

        /// Empty (logged) when a size is zero or more than the device draws into, the device has no such depth attachment or the backend fails.
        /// @p framebuffers lives as long as @p queue
        [[nodiscard]] static IntrusivePtr<VulkanGpuDepthTexture> Create(const VulkanDevice& device, const Sampling& sampling, VulkanRetireQueue& queue, VulkanGpuFramebuffers& framebuffers,
                                                                        uint32_t width, uint32_t height);

        /// Whether a pass of the writer's @p epoch has written the image. The writer begins a new epoch when it cannot tell any more
        [[nodiscard]] bool IsWritten(uint32_t epoch) const {
            return _writtenEpoch == epoch;
        }
        void MarkWritten(uint32_t epoch) {
            _writtenEpoch = epoch;
        }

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
        /// Of the texture set layout, so it binds to a texture slot of a pipeline; null like the view
        [[nodiscard]] VkDescriptorSet GetDescriptorSet() const {
            return _handles.Get().descriptorSet;
        }

    private:
        uint32_t _width = 0;
        uint32_t _height = 0;
        uint32_t _writtenEpoch = 0;
        // Gone when the handles read null
        VulkanGpuFramebuffers* _framebuffers = nullptr;
        VulkanOwnedHandles _handles;
    };

}  // namespace BECore
