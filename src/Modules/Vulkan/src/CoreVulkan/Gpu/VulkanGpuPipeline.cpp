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
                case VertexFormat::Uint8x4:
                    return VK_FORMAT_R8G8B8A8_UINT;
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
        const Optional<VulkanShaderInfo> shader = FindVulkanShader(desc.shader);
        if (!shader) {
            return std::unexpected(Refusal(desc, "the library has no such shader, or none that this backend can load"));
        }
        const ShaderInterface& declared = shader->declared;
        if (const GpuValidation valid = ValidatePipelineShader(desc, declared); !valid) {
            return std::unexpected(Refusal(desc, valid.error()));
        }

        const uint32_t numberedSlots = declared.NumberedTextureSlots();
        if (!VulkanTextureSlotsFit(numberedSlots, context.maxBoundDescriptorSets)) {
            return std::unexpected(Refusal(desc, Format("it reads {} numbered textures and each is a bound descriptor set after set 0, but the device binds {} sets at most", numberedSlots,
                                                        context.maxBoundDescriptorSets)));
        }

        // Only the attributes the shader reads: a location it does not read may be beyond what the device has
        Array<VkVertexInputAttributeDescription, 2 * kMaxVertexAttributes> attributes{};
        uint32_t attributeCount = 0;
        for (const uint32_t location : declared.vertexLocations) {
            if (const VertexAttribute* attribute = desc.vertexLayout.FindAttribute(location)) {
                attributes[attributeCount++] = {location, kVulkanVertexBinding, ToVkFormat(attribute->format), attribute->offset};
            } else if (const VertexAttribute* perInstance = desc.instanceLayout.FindAttribute(location)) {
                attributes[attributeCount++] = {location, kVulkanInstanceBinding, ToVkFormat(perInstance->format), perInstance->offset};
            }
        }

        const Array<VkVertexInputBindingDescription, 2> bindings{
            {{kVulkanVertexBinding, desc.vertexLayout.stride, VK_VERTEX_INPUT_RATE_VERTEX}, {kVulkanInstanceBinding, desc.instanceLayout.stride, VK_VERTEX_INPUT_RATE_INSTANCE}}};
        VkPipelineVertexInputStateCreateInfo vertexInput{};
        vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
        vertexInput.vertexBindingDescriptionCount = desc.IsInstanced() ? 2 : 1;
        vertexInput.pVertexBindingDescriptions = bindings.data();
        vertexInput.vertexAttributeDescriptionCount = attributeCount;
        vertexInput.pVertexAttributeDescriptions = attributes.data();

        Array<VkDescriptorSetLayout, 1 + kVulkanMaxTextureSlots> setLayouts{};
        const uint32_t setZero = (declared.frameConstantsSize != 0 ? kVulkanSetZeroFrame : 0) | (declared.storageStride != 0 ? kVulkanSetZeroStorage : 0) |
                                 (declared.screenTexture ? kVulkanSetZeroScreen : 0);
        setLayouts[0] = context.setZeroLayouts[setZero];
        for (uint32_t slot = 0; slot < numberedSlots; ++slot) {
            setLayouts[1 + slot] = context.textureSetLayout;
        }
        const VkPushConstantRange pushRange{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, declared.drawConstantsSize};

        VkPipelineLayoutCreateInfo layoutInfo{};
        layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        layoutInfo.setLayoutCount = 1 + numberedSlots;
        layoutInfo.pSetLayouts = setLayouts.data();
        layoutInfo.pushConstantRangeCount = declared.drawConstantsSize != 0 ? 1 : 0;
        layoutInfo.pPushConstantRanges = &pushRange;

        // Any variant of the family serves: they are compatible
        VulkanGpuPassKey passKey;
        passKey.colorFormat = desc.colorAttachment ? ToVkColorFormat(desc.colorFormat, context.colorFormat) : VK_FORMAT_UNDEFINED;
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
        return New<VulkanGpuPipeline>(desc, declared.textureSlots, setZero, queue, handles);
    }

}  // namespace BECore
