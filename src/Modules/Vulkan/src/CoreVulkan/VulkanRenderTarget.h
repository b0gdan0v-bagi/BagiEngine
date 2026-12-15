#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <CoreVulkan/Gpu/VulkanGpuDevice.h>
#include <CoreVulkan/VulkanDevice.h>
#include <CoreVulkan/VulkanTexturePipeline.h>
#include <vulkan/vulkan.h>

namespace BECore {

    // Vulkan offscreen render target for render-to-texture.
    // Created by VulkanRendererBackend::CreateRenderTarget() and CreateColorTarget().
    // Once a pass has written it, the image is ready to be sampled between passes: by a texture slot through GetDescriptorSet().
    class VulkanRenderTarget : public IRenderTarget {
    public:
        VulkanRenderTarget() = default;
        ~VulkanRenderTarget() override;

        /// @p format is the Vulkan format of @p colorFormat. @p texturePipeline gives the set of GetDescriptorSet() and must outlive the target.
        /// @p registerWithImGui gives GetImGuiTextureId() its set; only where the ImGui Vulkan backend runs, else the id stays null
        bool Initialize(const VulkanDevice& vulkanDevice, VulkanTexturePipeline& texturePipeline, ColorFormat colorFormat, VkFormat format, uint32_t width, uint32_t height, bool registerWithImGui);

        uint32_t GetWidth() const override {
            return _width;
        }
        uint32_t GetHeight() const override {
            return _height;
        }
        ColorFormat GetColorFormat() const override {
            return _colorFormat;
        }
        void* GetImGuiTextureId() const override {
            return _imguiTexId;
        }

        VkDevice GetDevice() const {
            return _device;
        }
        VkImage GetImage() const {
            return _image;
        }
        VkFormat GetFormat() const {
            return _format;
        }
        VkImageView GetImageView() const {
            return _imageView;
        }
        VkRenderPass GetRenderPass() const {
            return _renderPass;
        }
        VkFramebuffer GetFramebuffer() const {
            return _framebuffer;
        }
        VkExtent2D GetExtent() const {
            return {_width, _height};
        }
        /// Of the texture set layout, so the image binds to a texture slot of a pipeline in the layout every pass leaves it in; with the target's
        /// linear, clamp-to-edge sampler
        VkDescriptorSet GetDescriptorSet() const {
            return _descriptorSet;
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
        IntrusivePtr<VulkanGpuDevice> _gpuDevice;
        uint32_t _writtenEpoch = 0;
        VkDevice _device = VK_NULL_HANDLE;
        VkImage _image = VK_NULL_HANDLE;
        ColorFormat _colorFormat = ColorFormat::Output;
        VkFormat _format = VK_FORMAT_UNDEFINED;
        VkDeviceMemory _memory = VK_NULL_HANDLE;
        VkImageView _imageView = VK_NULL_HANDLE;
        VkSampler _sampler = VK_NULL_HANDLE;
        VkRenderPass _renderPass = VK_NULL_HANDLE;
        VkFramebuffer _framebuffer = VK_NULL_HANDLE;
        // Freed to its pool after the device is idle, like the image
        VkDescriptorSet _descriptorSet = VK_NULL_HANDLE;
        VkDescriptorPool _descriptorPool = VK_NULL_HANDLE;
        void* _imguiTexId = nullptr;
        uint32_t _width = 0;
        uint32_t _height = 0;
    };

}  // namespace BECore
