#include "VulkanGpuPipeline.h"

#include <BECore/Renderer/Gpu/GpuValidation.h>
#include <CoreVulkan/Gpu/VulkanGpuRenderPasses.h>
#include <CoreVulkan/Gpu/VulkanShaderTable.h>
#include <CoreVulkan/VulkanPipelineState.h>

namespace BECore {

    namespace {

        VkFormat ToVkFormat(VertexFormat format) {
            switch (format) {
                case VertexFormat::Float2:
                    return VK_FORMAT_R32G32_SFLOAT;
                case VertexFormat::Float3:
                    return VK_FORMAT_R32G32B32_SFLOAT;
                case VertexFormat::Float4:
                    return VK_FORMAT_R32G32B32A32_SFLOAT;
                case VertexFormat::Unorm8x4:
                    return VK_FORMAT_R8G8B8A8_UNORM;
            }
            return VK_FORMAT_UNDEFINED;
        }

        VkCullModeFlags ToVkCullMode(CullMode mode) {
            switch (mode) {
                case CullMode::None:
                    return VK_CULL_MODE_NONE;
                case CullMode::Back:
                    return VK_CULL_MODE_BACK_BIT;
                case CullMode::Front:
                    return VK_CULL_MODE_FRONT_BIT;
            }
            return VK_CULL_MODE_NONE;
        }

        VkCompareOp ToVkCompareOp(DepthCompare compare) {
            switch (compare) {
                case DepthCompare::Never:
                    return VK_COMPARE_OP_NEVER;
                case DepthCompare::Less:
                    return VK_COMPARE_OP_LESS;
                case DepthCompare::Equal:
                    return VK_COMPARE_OP_EQUAL;
                case DepthCompare::LessEqual:
                    return VK_COMPARE_OP_LESS_OR_EQUAL;
                case DepthCompare::Greater:
                    return VK_COMPARE_OP_GREATER;
                case DepthCompare::NotEqual:
                    return VK_COMPARE_OP_NOT_EQUAL;
                case DepthCompare::GreaterEqual:
                    return VK_COMPARE_OP_GREATER_OR_EQUAL;
                case DepthCompare::Always:
                    return VK_COMPARE_OP_ALWAYS;
            }
            return VK_COMPARE_OP_ALWAYS;
        }

        String Refusal(const PipelineDesc& desc, StringView reason) {
            return Format("Vulkan: pipeline '{}' of the shader '{}': {}", desc.debugName.ToStringView(), desc.shader.ToStringView(), reason);
        }

    }  // namespace

    std::expected<IntrusivePtr<VulkanGpuPipeline>, String> VulkanGpuPipeline::Create(const VulkanGpuPipelineContext& context, VulkanGpuRenderPasses& renderPasses, VulkanRetireQueue& queue,
                                                                                     const PipelineDesc& desc) {
        BE_PROFILE_SCOPE("VulkanGpuPipeline::Create");
        if (const GpuValidation valid = ValidatePipelineDesc(desc); !valid) {
            return std::unexpected(Refusal(desc, valid.error()));
        }
        const VulkanShaderInfo* shader = FindVulkanShader(desc.shader);
        if (shader == nullptr) {
            return std::unexpected(Refusal(desc, "the build has no such shader"));
        }
        const ShaderInterface& declared = *shader->declared;
        const bool hasFragment = declared.fragmentStage;
        if (desc.colorAttachment != hasFragment) {
            return std::unexpected(
                Refusal(desc, hasFragment ? "the shader writes a colour, the description has no colour attachment" : "the shader has no fragment stage, the description has a colour attachment"));
        }
        if (desc.frameConstantsSize != declared.frameConstantsSize || desc.drawConstantsSize != declared.drawConstantsSize) {
            return std::unexpected(Refusal(desc, Format("the shader declares {} bytes of frame and {} of draw constants, the description {} and {}", declared.frameConstantsSize,
                                                        declared.drawConstantsSize, desc.frameConstantsSize, desc.drawConstantsSize)));
        }

        // Only the attributes the shader reads: a location it does not read may be beyond what the device has
        Array<VkVertexInputAttributeDescription, kMaxVertexAttributes> attributes{};
        uint32_t attributeCount = 0;
        for (const uint32_t location : declared.vertexLocations) {
            const uint32_t before = attributeCount;
            for (uint32_t i = 0; i < desc.vertexLayout.attributeCount; ++i) {
                const VertexAttribute& attribute = desc.vertexLayout.attributes[i];
                if (attribute.location == location) {
                    attributes[attributeCount++] = {location, 0, ToVkFormat(attribute.format), attribute.offset};
                }
            }
            if (attributeCount == before) {
                return std::unexpected(Refusal(desc, Format("the shader reads location {}, which the vertex layout lacks", location)));
            }
        }

        const VkVertexInputBindingDescription binding{0, desc.vertexLayout.stride, VK_VERTEX_INPUT_RATE_VERTEX};
        VkPipelineVertexInputStateCreateInfo vertexInput{};
        vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
        vertexInput.vertexBindingDescriptionCount = 1;
        vertexInput.pVertexBindingDescriptions = &binding;
        vertexInput.vertexAttributeDescriptionCount = attributeCount;
        vertexInput.pVertexAttributeDescriptions = attributes.data();

        Array<VkDescriptorSetLayout, 1 + kVulkanMaxTextureSlots> setLayouts{};
        setLayouts[0] = declared.frameConstantsSize != 0 ? context.frameSetLayout : context.emptySetLayout;
        for (uint32_t slot = 0; slot < declared.textureSlots; ++slot) {
            setLayouts[1 + slot] = context.textureSetLayout;
        }
        const VkPushConstantRange pushRange{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, declared.drawConstantsSize};

        VkPipelineLayoutCreateInfo layoutInfo{};
        layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        layoutInfo.setLayoutCount = 1 + declared.textureSlots;
        layoutInfo.pSetLayouts = setLayouts.data();
        layoutInfo.pushConstantRangeCount = declared.drawConstantsSize != 0 ? 1 : 0;
        layoutInfo.pPushConstantRanges = &pushRange;

        // Any variant of the family serves: they are compatible
        VulkanGpuPassKey passKey;
        passKey.colorFormat = desc.colorAttachment ? context.colorFormat : VK_FORMAT_UNDEFINED;
        if (desc.depthFormat != DepthFormat::None) {
            passKey.depthLoadOp = PassLoadOp::Clear;
        }
        const VkRenderPass renderPass = renderPasses.Get(passKey);
        if (renderPass == VK_NULL_HANDLE) {
            return std::unexpected(Refusal(desc, "no render pass"));
        }

        VulkanGpuHandles handles;
        if (vkCreatePipelineLayout(context.device, &layoutInfo, nullptr, &handles.pipelineLayout) != VK_SUCCESS) {
            return std::unexpected(Refusal(desc, "vkCreatePipelineLayout failed"));
        }

        const VulkanRasterState state{desc.colorAttachment, ToVkCullMode(desc.cullMode), desc.depthTest, desc.depthWrite, ToVkCompareOp(desc.depthCompare), desc.blend};
        handles.pipeline = CreateGraphicsPipeline(context.device, renderPass, handles.pipelineLayout, shader->vertex, shader->fragment, vertexInput, state);
        if (handles.pipeline == VK_NULL_HANDLE) {
            handles.Destroy(context.device);
            return std::unexpected(Refusal(desc, "vkCreateGraphicsPipelines failed"));
        }
        return New<VulkanGpuPipeline>(desc, declared.textureSlots, queue, handles);
    }

}  // namespace BECore
