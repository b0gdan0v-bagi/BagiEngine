#include "WebGpuPipeline.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/Gpu/GpuValidation.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <BECore/Renderer/Shader/WgslProgram.h>
#include <CoreWebGpu/WebGpuBindings.h>

namespace BECore {

    namespace {

        // A stride and an offset of a vertex buffer
        constexpr uint32_t kLayoutAlignment = 4;

        String Refusal(const PipelineDesc& desc, StringView reason) {
            return Format("WebGPU: pipeline '{}' of the shader '{}': {}", desc.debugName.ToStringView(), desc.shader.ToStringView(), reason);
        }

        GpuValidation ValidateLayout(const char* what, const VertexLayout& layout) {
            bool aligned = layout.stride % kLayoutAlignment == 0;
            for (uint32_t i = 0; i < layout.attributeCount; ++i) {
                aligned = aligned && layout.attributes[i].offset % kLayoutAlignment == 0;
            }
            if (!aligned) {
                return std::unexpected(Format("the stride and the offsets of the {} layout must be multiples of {}", what, kLayoutAlignment));
            }
            return {};
        }

        WGPUVertexFormat ToWebGpuVertexFormat(VertexFormat format) {
            switch (format) {
                case VertexFormat::Float2:
                    return WGPUVertexFormat_Float32x2;
                case VertexFormat::Float3:
                    return WGPUVertexFormat_Float32x3;
                case VertexFormat::Float4:
                    return WGPUVertexFormat_Float32x4;
                case VertexFormat::Unorm8x4:
                    return WGPUVertexFormat_Unorm8x4;
                case VertexFormat::Uint8x4:
                    return WGPUVertexFormat_Uint8x4;
            }
            return WGPUVertexFormat_Force32;
        }

        WGPUCompareFunction ToWebGpuCompare(DepthCompare compare) {
            switch (compare) {
                case DepthCompare::Never:
                    return WGPUCompareFunction_Never;
                case DepthCompare::Less:
                    return WGPUCompareFunction_Less;
                case DepthCompare::Equal:
                    return WGPUCompareFunction_Equal;
                case DepthCompare::LessEqual:
                    return WGPUCompareFunction_LessEqual;
                case DepthCompare::Greater:
                    return WGPUCompareFunction_Greater;
                case DepthCompare::NotEqual:
                    return WGPUCompareFunction_NotEqual;
                case DepthCompare::GreaterEqual:
                    return WGPUCompareFunction_GreaterEqual;
                case DepthCompare::Always:
                    return WGPUCompareFunction_Always;
            }
            return WGPUCompareFunction_Always;
        }

        WGPUCullMode ToWebGpuCullMode(CullMode mode) {
            switch (mode) {
                case CullMode::None:
                    return WGPUCullMode_None;
                case CullMode::Back:
                    return WGPUCullMode_Back;
                case CullMode::Front:
                    return WGPUCullMode_Front;
            }
            return WGPUCullMode_None;
        }

        // The factors of the other GPU backends
        WGPUBlendState ToWebGpuBlend(BlendMode blend) {
            WGPUBlendState state = WGPU_BLEND_STATE_INIT;
            state.color.operation = WGPUBlendOperation_Add;
            state.alpha.operation = WGPUBlendOperation_Add;
            switch (blend) {
                case BlendMode::Alpha:
                    state.color.srcFactor = WGPUBlendFactor_SrcAlpha;
                    state.color.dstFactor = WGPUBlendFactor_OneMinusSrcAlpha;
                    state.alpha.srcFactor = WGPUBlendFactor_One;
                    state.alpha.dstFactor = WGPUBlendFactor_OneMinusSrcAlpha;
                    break;
                case BlendMode::Add:
                    state.color.srcFactor = WGPUBlendFactor_SrcAlpha;
                    state.color.dstFactor = WGPUBlendFactor_One;
                    state.alpha.srcFactor = WGPUBlendFactor_Zero;
                    state.alpha.dstFactor = WGPUBlendFactor_One;
                    break;
                case BlendMode::Multiply:
                    state.color.srcFactor = WGPUBlendFactor_Dst;
                    state.color.dstFactor = WGPUBlendFactor_OneMinusSrcAlpha;
                    state.alpha.srcFactor = WGPUBlendFactor_Zero;
                    state.alpha.dstFactor = WGPUBlendFactor_One;
                    break;
            }
            return state;
        }

        /// The attributes of one vertex buffer of a pipeline, in the array the descriptor points into
        struct BufferLayout {
            Array<WGPUVertexAttribute, kMaxVertexAttributes> attributes{};

            WGPUVertexBufferLayout Make(const VertexLayout& layout, WGPUVertexStepMode step) {
                for (uint32_t i = 0; i < layout.attributeCount; ++i) {
                    WGPUVertexAttribute attribute = WGPU_VERTEX_ATTRIBUTE_INIT;
                    attribute.format = ToWebGpuVertexFormat(layout.attributes[i].format);
                    attribute.offset = layout.attributes[i].offset;
                    attribute.shaderLocation = layout.attributes[i].location;
                    attributes[i] = attribute;
                }
                WGPUVertexBufferLayout made = WGPU_VERTEX_BUFFER_LAYOUT_INIT;
                made.stepMode = step;
                made.arrayStride = layout.stride;
                made.attributeCount = layout.attributeCount;
                made.attributes = attributes.data();
                return made;
            }
        };

        WebGpuShaderModulePtr MakeModule(WGPUDevice device, StringView source, StringView label) {
            WGPUShaderSourceWGSL code = WGPU_SHADER_SOURCE_WGSL_INIT;
            code.code = ToWebGpu(source);
            WGPUShaderModuleDescriptor descriptor = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
            descriptor.nextInChain = &code.chain;
            descriptor.label = ToWebGpu(label);
            return WebGpuShaderModulePtr(wgpuDeviceCreateShaderModule(device, &descriptor));
        }

    }  // namespace

    std::expected<IntrusivePtr<WebGpuPipeline>, String> WebGpuPipeline::Create(WGPUDevice device, WebGpuBindings& bindings, uint64_t deviceId, const PipelineDesc& desc) {
        BE_PROFILE_SCOPE("WebGpuPipeline::Create");
        if (const GpuValidation valid = ValidatePipelineDesc(desc); !valid) {
            return std::unexpected(Refusal(desc, valid.error()));
        }
        const Optional<WgslProgram> program = FindWgslProgram(CoreManager::GetShaderLibrary(), desc.shader);
        if (!program) {
            return std::unexpected(Refusal(desc, "the shader library has no Wgsl program for it: no layer has the shader, or no cook made its Wgsl form"));
        }
        const ShaderInterface& declared = program->declared;
        if (const GpuValidation valid = ValidatePipelineShader(desc, declared); !valid) {
            return std::unexpected(Refusal(desc, valid.error()));
        }
        if (desc.storageStride != 0) {
            return std::unexpected(Refusal(desc, "this device reads no storage block"));
        }
        if (const GpuValidation valid = ValidateLayout("vertex", desc.vertexLayout); !valid) {
            return std::unexpected(Refusal(desc, valid.error()));
        }
        if (const GpuValidation valid = ValidateLayout("instance", desc.instanceLayout); !valid) {
            return std::unexpected(Refusal(desc, valid.error()));
        }

        const StringView label = desc.debugName.ToStringView();
        WebGpuShaderModulePtr vertex = MakeModule(device, program->vertex, label);
        WebGpuShaderModulePtr fragment = desc.colorAttachment ? MakeModule(device, program->fragment, label) : WebGpuShaderModulePtr{};
        IntrusivePtr<WebGpuPipeline> pipeline = New<WebGpuPipeline>(desc, deviceId, declared.textureSlots, std::move(vertex), std::move(fragment));
        // The one without a depth texture is made now: it is what most draws take, and a refusal of the device belongs to the creation
        if (pipeline->GetHandle(device, bindings, 0) == nullptr) {
            return std::unexpected(Refusal(desc, "the device makes no pipeline"));
        }
        return pipeline;
    }

    WGPURenderPipeline WebGpuPipeline::GetHandle(WGPUDevice device, WebGpuBindings& bindings, uint32_t depthSlots) {
        for (const Variant& variant : _variants) {
            if (variant.depthSlots == depthSlots) {
                return variant.pipeline.get();
            }
        }
        BE_PROFILE_SCOPE("WebGpuPipeline::MakeVariant");

        Array<WGPUBindGroupLayout, 2> groups{bindings.GetConstantsLayout(_desc.frameConstantsSize, _desc.drawConstantsSize)};
        size_t groupCount = 1;
        if (_textureSlots != 0) {
            groups[groupCount++] = bindings.GetTextureLayout(_textureSlots, depthSlots);
        }
        WGPUPipelineLayoutDescriptor layoutDescriptor = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
        layoutDescriptor.bindGroupLayoutCount = groupCount;
        layoutDescriptor.bindGroupLayouts = groups.data();
        const WebGpuPipelineLayoutPtr layout(wgpuDeviceCreatePipelineLayout(device, &layoutDescriptor));

        // The vertex buffer takes slot 0 and the instance buffer the next one, as the device binds them
        Array<BufferLayout, 2> attributes;
        Array<WGPUVertexBufferLayout, 2> buffers{};
        size_t bufferCount = 0;
        if (_desc.vertexLayout.stride != 0) {
            buffers[bufferCount] = attributes[bufferCount].Make(_desc.vertexLayout, WGPUVertexStepMode_Vertex);
            ++bufferCount;
        }
        if (_desc.IsInstanced()) {
            buffers[bufferCount] = attributes[bufferCount].Make(_desc.instanceLayout, WGPUVertexStepMode_Instance);
            ++bufferCount;
        }

        WGPURenderPipelineDescriptor descriptor = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
        descriptor.label = ToWebGpu(_desc.debugName.ToStringView());
        descriptor.layout = layout.get();
        descriptor.vertex.module = _vertex.get();
        descriptor.vertex.bufferCount = bufferCount;
        descriptor.vertex.buffers = buffers.data();
        descriptor.primitive.topology = WGPUPrimitiveTopology_TriangleList;
        descriptor.primitive.frontFace = WGPUFrontFace_CCW;
        descriptor.primitive.cullMode = ToWebGpuCullMode(_desc.cullMode);

        WGPUDepthStencilState depth = WGPU_DEPTH_STENCIL_STATE_INIT;
        if (_desc.depthFormat != DepthFormat::None) {
            depth.format = WGPUTextureFormat_Depth32Float;
            depth.depthWriteEnabled = _desc.depthWrite ? WGPUOptionalBool_True : WGPUOptionalBool_False;
            depth.depthCompare = _desc.depthTest ? ToWebGpuCompare(_desc.depthCompare) : WGPUCompareFunction_Always;
            descriptor.depthStencil = &depth;
        }

        const WGPUBlendState blend = ToWebGpuBlend(_desc.blend);
        WGPUColorTargetState target = WGPU_COLOR_TARGET_STATE_INIT;
        target.format = _desc.colorFormat == ColorFormat::Rgba16Float ? WGPUTextureFormat_RGBA16Float : WGPUTextureFormat_RGBA8UnormSrgb;
        target.blend = &blend;
        WGPUFragmentState fragmentState = WGPU_FRAGMENT_STATE_INIT;
        fragmentState.module = _fragment.get();
        fragmentState.targetCount = 1;
        fragmentState.targets = &target;
        if (_desc.colorAttachment) {
            descriptor.fragment = &fragmentState;
        }

        WebGpuRenderPipelinePtr pipeline(wgpuDeviceCreateRenderPipeline(device, &descriptor));
        const WGPURenderPipeline handle = pipeline.get();
        _variants.push_back({depthSlots, std::move(pipeline)});
        return handle;
    }

}  // namespace BECore
