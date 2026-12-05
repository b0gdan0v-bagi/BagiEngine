#include "VulkanPipelineState.h"

#include <BECore/Logger/LogEvent.h>

namespace BECore {

    namespace {

        VkShaderModule CreateShaderModule(VkDevice device, const VulkanShaderStage& stage) {
            VkShaderModuleCreateInfo createInfo{};
            createInfo.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
            createInfo.codeSize = stage.sizeInBytes;
            createInfo.pCode = stage.code;

            VkShaderModule shaderModule = VK_NULL_HANDLE;
            if (vkCreateShaderModule(device, &createInfo, nullptr, &shaderModule) != VK_SUCCESS) {
                return VK_NULL_HANDLE;
            }
            return shaderModule;
        }

        // The alpha is the "over" operator for Alpha (ImGui::Image samples an offscreen target with blending, so its alpha must be what the draws
        // made, not just the last source alpha) and stays the target's for Add and Multiply, as on SDL
        VkPipelineColorBlendAttachmentState MakeBlendAttachment(BlendMode blend) {
            VkPipelineColorBlendAttachmentState attachment{};
            attachment.blendEnable = VK_TRUE;
            attachment.colorBlendOp = VK_BLEND_OP_ADD;
            attachment.alphaBlendOp = VK_BLEND_OP_ADD;
            attachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
            attachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
            attachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
            switch (blend) {
                case BlendMode::Alpha:
                    attachment.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
                    attachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
                    attachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
                    attachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
                    break;
                case BlendMode::Add:
                    attachment.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
                    attachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
                    break;
                case BlendMode::Multiply:
                    attachment.srcColorBlendFactor = VK_BLEND_FACTOR_DST_COLOR;
                    attachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
                    break;
            }
            return attachment;
        }

    }  // namespace

    VkPipeline CreatePipeline2D(VkDevice device, VkRenderPass renderPass, VkPipelineLayout layout, const VulkanShaderStage& vertex, const VulkanShaderStage& fragment,
                                const VkPipelineVertexInputStateCreateInfo& vertexInput) {
        return CreateGraphicsPipeline(device, renderPass, layout, vertex, fragment, vertexInput, VulkanRasterState{});
    }

    VkPipeline CreateGraphicsPipeline(VkDevice device, VkRenderPass renderPass, VkPipelineLayout layout, const VulkanShaderStage& vertex, const VulkanShaderStage& fragment,
                                      const VkPipelineVertexInputStateCreateInfo& vertexInput, const VulkanRasterState& state) {
        const bool hasFragment = fragment.code != nullptr;
        VkShaderModule vertModule = CreateShaderModule(device, vertex);
        VkShaderModule fragModule = hasFragment ? CreateShaderModule(device, fragment) : VK_NULL_HANDLE;
        if (vertModule == VK_NULL_HANDLE || (hasFragment && fragModule == VK_NULL_HANDLE)) {
            vkDestroyShaderModule(device, vertModule, nullptr);
            vkDestroyShaderModule(device, fragModule, nullptr);
            LOG_ERROR("Vulkan: failed to create the shader modules of a pipeline");
            return VK_NULL_HANDLE;
        }

        VkPipelineShaderStageCreateInfo stages[2]{};
        stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
        stages[0].module = vertModule;
        stages[0].pName = "main";
        stages[0].pSpecializationInfo = vertex.specialization;

        stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        stages[1].module = fragModule;
        stages[1].pName = "main";
        stages[1].pSpecializationInfo = fragment.specialization;

        VkPipelineInputAssemblyStateCreateInfo inputAssembly{};
        inputAssembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
        inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

        // Viewport and scissor are dynamic so no recreation is needed on resize
        VkPipelineViewportStateCreateInfo viewportState{};
        viewportState.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
        viewportState.viewportCount = 1;
        viewportState.scissorCount = 1;

        VkPipelineRasterizationStateCreateInfo rasterizer{};
        rasterizer.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
        rasterizer.polygonMode = VK_POLYGON_MODE_FILL;
        rasterizer.cullMode = state.cullMode;
        rasterizer.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        rasterizer.lineWidth = 1.0f;

        VkPipelineMultisampleStateCreateInfo multisample{};
        multisample.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
        multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

        // Vulkan writes depth only with the test on, so a pipeline that writes without testing tests with Always
        VkPipelineDepthStencilStateCreateInfo depthStencil{};
        depthStencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
        depthStencil.depthTestEnable = state.depthTest || state.depthWrite ? VK_TRUE : VK_FALSE;
        depthStencil.depthWriteEnable = state.depthWrite ? VK_TRUE : VK_FALSE;
        depthStencil.depthCompareOp = state.depthTest ? state.depthCompare : VK_COMPARE_OP_ALWAYS;

        const VkPipelineColorBlendAttachmentState blendAttachment = MakeBlendAttachment(state.blend);

        VkPipelineColorBlendStateCreateInfo colorBlend{};
        colorBlend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
        colorBlend.attachmentCount = state.colorAttachment ? 1 : 0;
        colorBlend.pAttachments = &blendAttachment;

        constexpr VkDynamicState kDynamicStates[] = {
            VK_DYNAMIC_STATE_VIEWPORT,
            VK_DYNAMIC_STATE_SCISSOR,
        };

        VkPipelineDynamicStateCreateInfo dynamicState{};
        dynamicState.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
        dynamicState.dynamicStateCount = static_cast<uint32_t>(std::size(kDynamicStates));
        dynamicState.pDynamicStates = kDynamicStates;

        VkGraphicsPipelineCreateInfo pipelineInfo{};
        pipelineInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
        pipelineInfo.stageCount = hasFragment ? static_cast<uint32_t>(std::size(stages)) : 1;  // the vertex stage is the first
        pipelineInfo.pStages = stages;
        pipelineInfo.pVertexInputState = &vertexInput;
        pipelineInfo.pInputAssemblyState = &inputAssembly;
        pipelineInfo.pViewportState = &viewportState;
        pipelineInfo.pRasterizationState = &rasterizer;
        pipelineInfo.pMultisampleState = &multisample;
        pipelineInfo.pDepthStencilState = &depthStencil;
        pipelineInfo.pColorBlendState = &colorBlend;
        pipelineInfo.pDynamicState = &dynamicState;
        pipelineInfo.layout = layout;
        pipelineInfo.renderPass = renderPass;
        pipelineInfo.subpass = 0;

        VkPipeline pipeline = VK_NULL_HANDLE;
        const VkResult result = vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &pipeline);

        vkDestroyShaderModule(device, vertModule, nullptr);
        vkDestroyShaderModule(device, fragModule, nullptr);

        if (result != VK_SUCCESS) {
            LOG_ERROR("Vulkan: vkCreateGraphicsPipelines failed with VkResult {}", static_cast<int>(result));
            return VK_NULL_HANDLE;
        }
        return pipeline;
    }

}  // namespace BECore
