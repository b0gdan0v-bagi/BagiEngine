#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/Gpu/IGpuPipeline.h>
#include <BECore/Types/Types.h>
#include <CoreVulkan/Gpu/VulkanRetireQueue.h>
#include <cstdint>
#include <expected>
#include <vulkan/vulkan.h>

namespace BECore {

    class VulkanGpuRenderPasses;

    /// The vertex buffer bindings of a pipeline: the vertices, and the instances of one with an instance layout
    inline constexpr uint32_t kVulkanVertexBinding = 0;
    inline constexpr uint32_t kVulkanInstanceBinding = 1;

    /// The bound descriptor sets every Vulkan device has (`maxBoundDescriptorSets` is at least this)
    inline constexpr uint32_t kVulkanGuaranteedBoundSets = 4;

    /// Whether a pipeline of @p numberedSlots numbered texture slots can be bound on a device with @p maxBoundDescriptorSets: set 0 and one set
    /// per such slot
    [[nodiscard]] constexpr bool VulkanTextureSlotsFit(uint32_t numberedSlots, uint32_t maxBoundDescriptorSets) {
        return numberedSlots < maxBoundDescriptorSets;
    }

    /// What set 0 of a pipeline holds, a bit per binding of it: the pipeline's set 0 layout has the bindings of the bits its shader declares
    inline constexpr uint32_t kVulkanSetZeroFrame = 1u << 0;    ///< binding 0: the Frame block, a dynamic uniform buffer
    inline constexpr uint32_t kVulkanSetZeroStorage = 1u << 1;  ///< binding 1: the frame storage block, read by the vertex stage
    inline constexpr uint32_t kVulkanSetZeroScreen = 1u << 2;   ///< binding 2: the screen texture, read by the fragment stage
    inline constexpr uint32_t kVulkanSetZeroBindings = 3;
    inline constexpr uint32_t kVulkanSetZeroKinds = 1u << kVulkanSetZeroBindings;  ///< every combination of the bits

    /// What the pipelines of one owner share
    struct VulkanGpuPipelineContext {
        VkDevice device = VK_NULL_HANDLE;
        uint32_t maxBoundDescriptorSets = kVulkanGuaranteedBoundSets;  ///< of the physical device, read once when the context is made
        VkFormat colorFormat = VK_FORMAT_UNDEFINED;               ///< of ColorFormat::Output: the back buffer and the targets of CreateRenderTarget()
        VkDescriptorSetLayout textureSetLayout = VK_NULL_HANDLE;  ///< set 1 + slot: the layout of a VulkanTexture's own set
        /// Set 0 by the bits of what it holds; the one of no bits is empty, so that the texture sets keep their numbers
        Array<VkDescriptorSetLayout, kVulkanSetZeroKinds> setZeroLayouts{};
    };

    /// A pipeline of a PipelineDesc and a shader of the build, with dynamic viewport and scissor. The Draw block is a push constant range of
    /// the vertex and fragment stages.
    class VulkanGpuPipeline final : public IGpuPipeline {
    public:
        VulkanGpuPipeline(const PipelineDesc& desc, uint32_t textureSlots, uint32_t setZero, VulkanRetireQueue& queue, const VulkanGpuHandles& handles)
            : _desc(desc), _textureSlots(textureSlots), _setZero(setZero), _handles(queue, handles) {}

        /// A pipeline of @p desc, or why not: ValidatePipelineDesc() refuses it, the library has no such shader, a constants size differs from
        /// the shader's, it declares more numbered texture slots than the device has bound sets for (`VulkanTextureSlotsFit()`), neither layout has a
        /// location the shader reads, or Vulkan fails
        [[nodiscard]] static std::expected<IntrusivePtr<VulkanGpuPipeline>, String> Create(const VulkanGpuPipelineContext& context, VulkanGpuRenderPasses& renderPasses, VulkanRetireQueue& queue,
                                                                                           const PipelineDesc& desc);

        const PipelineDesc& GetDesc() const override {
            return _desc;
        }
        /// Null once the owner of the queue is destroyed, like the layout
        [[nodiscard]] VkPipeline GetVkPipeline() const {
            return _handles.Get().pipeline;
        }
        [[nodiscard]] VkPipelineLayout GetLayout() const {
            return _handles.Get().pipelineLayout;
        }
        /// The texture slots the shader reads, the screen texture's included
        [[nodiscard]] uint32_t GetTextureSlotCount() const {
            return _textureSlots;
        }
        /// The slots that are a set each; the screen texture's, when there is one, is the slot after them
        [[nodiscard]] uint32_t GetNumberedSlotCount() const {
            return _textureSlots - ((_setZero & kVulkanSetZeroScreen) != 0 ? 1 : 0);
        }
        /// The bits (kVulkanSetZero...) of what set 0 holds
        [[nodiscard]] uint32_t GetSetZero() const {
            return _setZero;
        }
        /// Whether both layouts are made of the same description, so Vulkan counts them compatible: what is bound for one pipeline stays bound
        /// for the other. Of pipelines of one owner, whose set layouts are shared
        [[nodiscard]] bool HasSameLayout(const VulkanGpuPipeline& other) const {
            return _setZero == other._setZero && _textureSlots == other._textureSlots && _desc.drawConstantsSize == other._desc.drawConstantsSize;
        }

    private:
        PipelineDesc _desc;
        uint32_t _textureSlots = 0;
        uint32_t _setZero = 0;
        VulkanOwnedHandles _handles;
    };

}  // namespace BECore
