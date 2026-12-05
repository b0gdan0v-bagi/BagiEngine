#include "SdlGpuPipeline.h"

#include <BECore/Renderer/Gpu/GpuValidation.h>
#include <CoreSdlGpu/SdlGpuFormats.h>
#include <CoreSdlGpu/SdlGpuShaderTable.h>

namespace BECore {

    namespace {

        // Metal takes a vertex stride and an attribute offset in multiples of this, and ends the process on another
        constexpr uint32_t kVertexAlignment = 4;
        constexpr uint32_t kVertexBufferSlot = 0;

        SDL_GPUVertexElementFormat ToSdlVertexFormat(VertexFormat format) {
            switch (format) {
                case VertexFormat::Float2:
                    return SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
                case VertexFormat::Float3:
                    return SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
                case VertexFormat::Float4:
                    return SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
                case VertexFormat::Unorm8x4:
                    return SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM;
            }
            return SDL_GPU_VERTEXELEMENTFORMAT_INVALID;
        }

        SDL_GPUCullMode ToSdlCullMode(CullMode mode) {
            switch (mode) {
                case CullMode::None:
                    return SDL_GPU_CULLMODE_NONE;
                case CullMode::Back:
                    return SDL_GPU_CULLMODE_BACK;
                case CullMode::Front:
                    return SDL_GPU_CULLMODE_FRONT;
            }
            return SDL_GPU_CULLMODE_NONE;
        }

        SDL_GPUCompareOp ToSdlCompareOp(DepthCompare compare) {
            switch (compare) {
                case DepthCompare::Never:
                    return SDL_GPU_COMPAREOP_NEVER;
                case DepthCompare::Less:
                    return SDL_GPU_COMPAREOP_LESS;
                case DepthCompare::Equal:
                    return SDL_GPU_COMPAREOP_EQUAL;
                case DepthCompare::LessEqual:
                    return SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
                case DepthCompare::Greater:
                    return SDL_GPU_COMPAREOP_GREATER;
                case DepthCompare::NotEqual:
                    return SDL_GPU_COMPAREOP_NOT_EQUAL;
                case DepthCompare::GreaterEqual:
                    return SDL_GPU_COMPAREOP_GREATER_OR_EQUAL;
                case DepthCompare::Always:
                    return SDL_GPU_COMPAREOP_ALWAYS;
            }
            return SDL_GPU_COMPAREOP_ALWAYS;
        }

        // As the Vulkan backend: the alpha is the "over" operator for Alpha and stays the target's for Add and Multiply
        SDL_GPUColorTargetBlendState MakeBlendState(BlendMode blend) {
            SDL_GPUColorTargetBlendState state{};
            state.enable_blend = true;
            state.color_blend_op = SDL_GPU_BLENDOP_ADD;
            state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
            state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
            state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
            switch (blend) {
                case BlendMode::Alpha:
                    state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
                    state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
                    state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
                    state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
                    break;
                case BlendMode::Add:
                    state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
                    state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
                    break;
                case BlendMode::Multiply:
                    state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_DST_COLOR;
                    state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
                    break;
            }
            return state;
        }

        String Refusal(const PipelineDesc& desc, StringView reason) {
            return Format("SDL GPU: pipeline '{}' of the shader '{}': {}", desc.debugName.ToStringView(), desc.shader.ToStringView(), reason);
        }

        GpuValidation ValidateAlignment(const VertexLayout& layout) {
            bool aligned = layout.stride % kVertexAlignment == 0;
            for (uint32_t i = 0; i < layout.attributeCount; ++i) {
                aligned = aligned && layout.attributes[i].offset % kVertexAlignment == 0;
            }
            if (!aligned) {
                return std::unexpected(Format("the stride and the offsets of the vertex layout must be multiples of {}", kVertexAlignment));
            }
            return {};
        }

        SDL_GPUGraphicsPipeline* CreateSdlPipeline(SDL_GPUDevice& device, const PipelineDesc& desc, const ShaderInterface& declared, SDL_GPUShader& vertex, SDL_GPUShader& fragment) {
            // Only the attributes the shader reads: a location it does not read may be beyond what the device has
            Array<SDL_GPUVertexAttribute, kMaxVertexAttributes> attributes{};
            uint32_t attributeCount = 0;
            for (const uint32_t location : declared.vertexLocations) {
                for (uint32_t i = 0; i < desc.vertexLayout.attributeCount; ++i) {
                    const VertexAttribute& attribute = desc.vertexLayout.attributes[i];
                    if (attribute.location == location) {
                        attributes[attributeCount++] = {location, kVertexBufferSlot, ToSdlVertexFormat(attribute.format), attribute.offset};
                    }
                }
            }
            const SDL_GPUVertexBufferDescription buffer{kVertexBufferSlot, desc.vertexLayout.stride, SDL_GPU_VERTEXINPUTRATE_VERTEX, 0};

            SDL_GPUColorTargetDescription color{};
            color.format = kSdlGpuColorFormat;
            color.blend_state = MakeBlendState(desc.blend);

            SDL_GPUGraphicsPipelineCreateInfo info{};
            info.vertex_shader = &vertex;
            info.fragment_shader = &fragment;
            info.vertex_input_state.vertex_buffer_descriptions = &buffer;
            info.vertex_input_state.num_vertex_buffers = 1;
            info.vertex_input_state.vertex_attributes = attributes.data();
            info.vertex_input_state.num_vertex_attributes = attributeCount;
            info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
            info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
            info.rasterizer_state.cull_mode = ToSdlCullMode(desc.cullMode);
            info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
            // Without it SDL clamps the depth, and what lies beyond the volume would be drawn
            info.rasterizer_state.enable_depth_clip = true;
            // SDL writes depth only with the test on, so a pipeline that writes without testing tests with Always
            info.depth_stencil_state.enable_depth_test = desc.depthTest || desc.depthWrite;
            info.depth_stencil_state.enable_depth_write = desc.depthWrite;
            info.depth_stencil_state.compare_op = desc.depthTest ? ToSdlCompareOp(desc.depthCompare) : SDL_GPU_COMPAREOP_ALWAYS;
            info.target_info.color_target_descriptions = &color;
            info.target_info.num_color_targets = desc.colorAttachment ? 1 : 0;
            info.target_info.has_depth_stencil_target = desc.depthFormat != DepthFormat::None;
            info.target_info.depth_stencil_format = kSdlGpuDepthFormat;
            return SDL_CreateGPUGraphicsPipeline(&device, &info);
        }

    }  // namespace

    std::expected<IntrusivePtr<SdlGpuPipeline>, String> SdlGpuPipeline::Create(SDL_GPUDevice& device, SdlGpuDriver driver, SdlGpuObjects& objects, const PipelineDesc& desc) {
        BE_PROFILE_SCOPE("SdlGpuPipeline::Create");
        if (const GpuValidation valid = ValidatePipelineDesc(desc); !valid) {
            return std::unexpected(Refusal(desc, valid.error()));
        }
        const Optional<SdlGpuShader> shader = FindSdlGpuShader(desc.shader, driver);
        if (!shader) {
            return std::unexpected(Refusal(desc, "the build has no such shader"));
        }
        const ShaderInterface& declared = *shader->declared;
        if (const GpuValidation valid = ValidatePipelineShader(desc, declared); !valid) {
            return std::unexpected(Refusal(desc, valid.error()));
        }
        if (const GpuValidation valid = ValidateAlignment(desc.vertexLayout); !valid) {
            return std::unexpected(Refusal(desc, valid.error()));
        }

        SDL_GPUShader* vertex = CreateSdlGpuShader(device, driver, SdlGpuShaderStage::Vertex, shader->vertex);
        SDL_GPUShader* fragment = vertex ? CreateSdlGpuShader(device, driver, SdlGpuShaderStage::Fragment, shader->fragment) : nullptr;
        SdlGpuHandles handles;
        if (fragment) {
            handles.pipeline = CreateSdlPipeline(device, desc, declared, *vertex, *fragment);
        }
        const String failure = handles.pipeline ? String() : Format("SDL cannot make it: {}", SDL_GetError());
        // The pipeline keeps what it needs of them
        if (vertex) {
            SDL_ReleaseGPUShader(&device, vertex);
        }
        if (fragment) {
            SDL_ReleaseGPUShader(&device, fragment);
        }
        if (!handles.pipeline) {
            return std::unexpected(Refusal(desc, failure));
        }
        return New<SdlGpuPipeline>(desc, declared.textureSlots, objects, handles);
    }

}  // namespace BECore
