#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Types/Containers.h>
#include <CoreVulkan/Gpu/VulkanGpuDevice.h>
#include <CoreVulkan/Gpu/VulkanRetireQueue.h>
#include <CoreVulkan/VulkanDevice.h>
#include <CoreVulkan/VulkanTexturePipeline.h>
#include <vulkan/vulkan.h>

namespace BECore {

    // Vulkan offscreen render target for render-to-texture.
    // Created by VulkanRendererBackend::CreateRenderTarget() and CreateColorTarget().
    // Once a pass has written it, the image is ready to be sampled between passes: by a texture slot through GetDescriptorSet().
    // The last reference may be released at any point of a frame: the Vulkan objects go to the backend's retire queue. A target may outlive
    // the backend: the queue's Destroy() takes its objects, and every handle reads null from then on.
    class VulkanRenderTarget : public IRenderTarget {
    public:
        VulkanRenderTarget() = default;
        ~VulkanRenderTarget() override;

        /// @p format is the Vulkan format of @p colorFormat. @p texturePipeline gives the set of GetDescriptorSet() and must outlive the target.
        /// @p queue is initialized. With a @p clearPool the image is cleared to opaque black by a submit from it that nobody waits for, and the pool
        /// must live as long as the queue; with VK_NULL_HANDLE it has no content until a pass writes it. @p shownByImGui makes GetImGuiTextureId()
        /// answer the set of GetDescriptorSet(), else null
        bool Initialize(const VulkanDevice& vulkanDevice, VkCommandPool clearPool, VulkanTexturePipeline& texturePipeline, VulkanRetireQueue& queue, ColorFormat colorFormat, VkFormat format,
                        uint32_t width, uint32_t height, bool shownByImGui);

        uint32_t GetWidth() const override {
            return _width;
        }
        uint32_t GetHeight() const override {
            return _height;
        }
        ColorFormat GetColorFormat() const override {
            return _colorFormat;
        }
        // ImGui's backend binds it as a set of its own: the texture set layout is defined as ImGui's is
        void* GetImGuiTextureId() const override {
            return _shownByImGui ? static_cast<void*>(GetDescriptorSet()) : nullptr;
        }

        VkDevice GetDevice() const {
            return _device;
        }
        VkImage GetImage() const {
            return GetHandles().image;
        }
        VkFormat GetFormat() const {
            return _format;
        }
        VkImageView GetImageView() const {
            return GetHandles().imageView;
        }
        VkRenderPass GetRenderPass() const {
            return GetHandles().renderPass;
        }
        VkFramebuffer GetFramebuffer() const {
            return GetHandles().framebuffer;
        }
        VkExtent2D GetExtent() const {
            return {_width, _height};
        }
        /// Of the texture set layout, so the image binds to a texture slot of a pipeline in the layout every pass leaves it in; with the target's
        /// linear, clamp-to-edge sampler
        VkDescriptorSet GetDescriptorSet() const {
            return GetHandles().descriptorSet;
        }

        /// Whether a pass of the writer's @p epoch has written the image, so that a pass may load it
        bool IsWritten(uint32_t epoch) const {
            return _writtenEpoch == epoch;
        }
        void MarkWritten(uint32_t epoch) {
            _writtenEpoch = epoch;
        }

        /// A pass of @p device draws into the target: the framebuffers it makes for the target go with the target
        void SetGpuDevice(IntrusivePtr<VulkanGpuDevice> device) {
            _gpuDevice = std::move(device);
        }

    private:
        // Null handles before a successful Initialize()
        [[nodiscard]] const VulkanGpuHandles& GetHandles() const {
            static const VulkanGpuHandles kNone;
            return _handles ? _handles->Get() : kNone;
        }

        IntrusivePtr<VulkanGpuDevice> _gpuDevice;
        // Declared after _gpuDevice, which owns the queue they go to
        UniquePtr<VulkanOwnedHandles> _handles;
        uint32_t _writtenEpoch = 0;
        VkDevice _device = VK_NULL_HANDLE;
        ColorFormat _colorFormat = ColorFormat::Output;
        VkFormat _format = VK_FORMAT_UNDEFINED;
        bool _shownByImGui = false;
        uint32_t _width = 0;
        uint32_t _height = 0;
    };

}  // namespace BECore
