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

    /// Whether a pipeline of @p textureSlots slots can be bound on a device with @p maxBoundDescriptorSets: set 0 and one set per slot
    [[nodiscard]] constexpr bool VulkanTextureSlotsFit(uint32_t textureSlots, uint32_t maxBoundDescriptorSets) {
        return textureSlots < maxBoundDescriptorSets;
    }

    /// What the pipelines of one owner share
    struct VulkanGpuPipelineContext {
        VkDevice device = VK_NULL_HANDLE;
        uint32_t maxBoundDescriptorSets = kVulkanGuaranteedBoundSets;  ///< of the physical device, read once when the context is made
        VkFormat colorFormat = VK_FORMAT_UNDEFINED;               ///< of ColorFormat::Output: the back buffer and the targets of CreateRenderTarget()
        VkDescriptorSetLayout frameSetLayout = VK_NULL_HANDLE;    ///< set 0 of a shader with a Frame block: one dynamic uniform buffer at binding 0
        VkDescriptorSetLayout emptySetLayout = VK_NULL_HANDLE;    ///< set 0 of a shader without one, so that the texture sets keep their numbers
        VkDescriptorSetLayout textureSetLayout = VK_NULL_HANDLE;  ///< set 1 + slot: the layout of a VulkanTexture's own set
        /// set 0 of a shader that reads frame storage: the buffer of frameSetLayout and a storage buffer of the vertex stage at binding 1
        VkDescriptorSetLayout frameStorageSetLayout = VK_NULL_HANDLE;
    };

    /// A pipeline of a PipelineDesc and a shader of the build, with dynamic viewport and scissor. The Draw block is a push constant range of
    /// the vertex and fragment stages.
    class VulkanGpuPipeline final : public IGpuPipeline {
    public:
        VulkanGpuPipeline(const PipelineDesc& desc, uint32_t textureSlots, VulkanRetireQueue& queue, const VulkanGpuHandles& handles)
            : _desc(desc), _textureSlots(textureSlots), _handles(queue, handles) {}

        /// A pipeline of @p desc, or why not: ValidatePipelineDesc() refuses it, the library has no such shader, a constants size differs from
        /// the shader's, it declares more texture slots than the device has bound sets for (`VulkanTextureSlotsFit()`), neither layout has a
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
        /// The texture slots the shader reads; the layout has no set for a higher one
        [[nodiscard]] uint32_t GetTextureSlotCount() const {
            return _textureSlots;
        }

    private:
        PipelineDesc _desc;
        uint32_t _textureSlots = 0;
        VulkanOwnedHandles _handles;
    };

}  // namespace BECore
