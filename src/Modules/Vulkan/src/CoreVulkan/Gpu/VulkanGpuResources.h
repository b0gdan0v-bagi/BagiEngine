#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/Gpu/IGpuBuffer.h>
#include <BECore/Renderer/Gpu/IGpuDepthTexture.h>
#include <BECore/Renderer/Gpu/IGpuPipeline.h>
#include <BECore/Types/Types.h>
#include <CoreVulkan/Gpu/VulkanGpuFramebuffers.h>
#include <CoreVulkan/Gpu/VulkanGpuPipeline.h>
#include <CoreVulkan/Gpu/VulkanGpuRenderPasses.h>
#include <CoreVulkan/Gpu/VulkanRetireQueue.h>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <vulkan/vulkan.h>

namespace BECore {

    class VulkanDevice;
    class VulkanTexturePipeline;

    /**
     * The owner of the GPU objects of IGpuDevice on one Vulkan device: it makes the buffers, depth textures and pipelines, holds what they
     * share (set layouts, the sampler of depth textures, render passes, framebuffers) and destroys the released ones when no frame can use them (VulkanRetireQueue).
     *
     * A resource may outlive Destroy(): its Vulkan objects are gone by then, its handles read null and releasing it does nothing.
     * Before Initialize() and after Destroy() the Create calls give nothing. Main thread only.
     */
    class VulkanGpuResources {
    public:
        /// What it borrows from the backend, all of it alive until Destroy()
        struct Setup {
            const VulkanDevice* device = nullptr;
            VkCommandPool commandPool = VK_NULL_HANDLE;        ///< for the uploads
            VkFormat colorFormat = VK_FORMAT_UNDEFINED;        ///< of the back buffer and the render targets
            VulkanTexturePipeline* texturePipeline = nullptr;  ///< the set layout of a texture slot; its pools give the sets of the depth textures
            uint32_t framesInFlight = 0;
            uint32_t frameSlot = 0;  ///< of the frame being recorded, when one is (VulkanRetireQueue::Initialize())
        };

        VulkanGpuResources() = default;
        ~VulkanGpuResources();

        VulkanGpuResources(const VulkanGpuResources&) = delete;
        VulkanGpuResources& operator=(const VulkanGpuResources&) = delete;

        /// False (logged) when the set layouts or the sampler cannot be made
        bool Initialize(const Setup& setup);

        /// Destroys everything, the objects of the resources still alive included. The GPU must be idle. Safe to repeat.
        void Destroy();

        /// VulkanRetireQueue::BeginFrame()
        void BeginFrame(uint32_t slot) {
            _retireQueue.BeginFrame(slot);
        }

        /// As IGpuDevice::CreateBuffer()
        [[nodiscard]] IntrusivePtr<IGpuBuffer> CreateBuffer(const BufferDesc& desc, Span<const std::byte> initial);
        /// As IGpuDevice::CreatePipeline()
        [[nodiscard]] std::expected<IntrusivePtr<IGpuPipeline>, String> CreatePipeline(const PipelineDesc& desc);
        /// As IGpuDevice::CreateDepthTexture()
        [[nodiscard]] IntrusivePtr<IGpuDepthTexture> CreateDepthTexture(uint32_t width, uint32_t height);

        [[nodiscard]] VkFormat GetColorFormat() const {
            return _setup.colorFormat;
        }
        /// As IGpuDevice::SupportsColorFormat(): the device draws into, samples with linear filtering and blends in kVulkanFloatColorFormat
        [[nodiscard]] bool SupportsColorFormat(ColorFormat format) const {
            return format == ColorFormat::Output || (format == ColorFormat::Rgba16Float && _floatTargets);
        }
        [[nodiscard]] VulkanGpuRenderPasses& GetRenderPasses() {
            return _renderPasses;
        }
        [[nodiscard]] VulkanGpuFramebuffers& GetFramebuffers() {
            return _framebuffers;
        }
        [[nodiscard]] const VulkanRetireQueue& GetRetireQueue() const {
            return _retireQueue;
        }
        /// For the descriptor sets of the Frame block
        [[nodiscard]] VkDescriptorSetLayout GetFrameSetLayout() const {
            return _pipelineContext.frameSetLayout;
        }
        /// For the descriptor sets of the Frame block with frame storage
        [[nodiscard]] VkDescriptorSetLayout GetFrameStorageSetLayout() const {
            return _pipelineContext.frameStorageSetLayout;
        }

    private:
        Setup _setup;
        VkSampler _depthSampler = VK_NULL_HANDLE;
        bool _floatTargets = false;
        VulkanGpuPipelineContext _pipelineContext;
        VulkanGpuRenderPasses _renderPasses;
        VulkanRetireQueue _retireQueue;
        VulkanGpuFramebuffers _framebuffers;
    };

}  // namespace BECore
