#pragma once

#include <BECore/Renderer/BlendMode.h>
#include <cstdint>
#include <vulkan/vulkan.h>

namespace BECore {

    /// One shader stage of a pipeline: SPIR-V words (the `k*Spv` arrays of the generated headers) and the
    /// specialization constants of the stage, if it has any. The pointers must stay valid until CreatePipeline2D returns.
    struct VulkanShaderStage {
        const uint32_t* code = nullptr;
        uint32_t sizeInBytes = 0;
        const VkSpecializationInfo* specialization = nullptr;
    };

    /// What pipelines differ in besides their stages, vertex input, layout and render pass. The defaults are the 2D ones.
    struct VulkanRasterState {
        bool colorAttachment = true;                   ///< false: for a subpass without colour; `blend` is not read
        VkCullModeFlags cullMode = VK_CULL_MODE_NONE;  ///< the front face is counter-clockwise
        bool depthTest = false;
        bool depthWrite = false;
        VkCompareOp depthCompare = VK_COMPARE_OP_ALWAYS;  ///< used with depthTest only
        BlendMode blend = BlendMode::Alpha;               ///< the colour, on straight alpha
    };

    /**
     * Makes a graphics pipeline: triangle list, dynamic viewport and scissor, filled triangles, one sample, no stencil, one colour attachment
     * unless the state says none. A @p fragment without code is no fragment stage: the pipeline writes depth alone.
     * Returns VK_NULL_HANDLE when a shader module or the pipeline cannot be made; the cause is logged.
     */
    [[nodiscard]] VkPipeline CreateGraphicsPipeline(VkDevice device, VkRenderPass renderPass, VkPipelineLayout layout, const VulkanShaderStage& vertex, const VulkanShaderStage& fragment,
                                                    const VkPipelineVertexInputStateCreateInfo& vertexInput, const VulkanRasterState& state);

    /**
     * CreateGraphicsPipeline() with the state every 2D pipeline of the backend shares (the defaults of VulkanRasterState): no culling, no depth,
     * alpha blending. A pipeline gives only what differs: the stages, the vertex input, the layout and the render pass.
     */
    [[nodiscard]] VkPipeline CreatePipeline2D(VkDevice device, VkRenderPass renderPass, VkPipelineLayout layout, const VulkanShaderStage& vertex, const VulkanShaderStage& fragment,
                                              const VkPipelineVertexInputStateCreateInfo& vertexInput);

}  // namespace BECore
