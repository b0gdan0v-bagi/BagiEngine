#include "WebGlPipeline.h"

#include <BECore/Renderer/Gpu/GpuValidation.h>
#include <CoreWebGl/WebGlProgram.h>
#include <CoreWebGl/WebGlShaderTable.h>
#include <GLES3/gl3.h>

namespace BECore {

    namespace {

        // WebGL's limit of a vertex stride
        constexpr uint32_t kMaxStride = 255;
        constexpr GLsizei kNameBytes = 128;
        // What spirv-cross ends the name of a block with: the push constant of the SPIR-V is the Draw slot (cmake/BagiShaders.cmake)
        constexpr StringView kFrameBlockSuffix = "_std140";
        constexpr StringView kDrawBlockSuffix = "_std430";

        String Refusal(const PipelineDesc& desc, StringView reason) {
            return Format("WebGL: pipeline '{}' of the shader '{}': {}", desc.debugName.ToStringView(), desc.shader.ToStringView(), reason);
        }

        // WebGL takes an offset and a stride that are multiples of the size of a component, and raises an error on others
        GpuValidation ValidateLayout(const char* what, const VertexLayout& layout) {
            for (uint32_t i = 0; i < layout.attributeCount; ++i) {
                const VertexAttribute& attribute = layout.attributes[i];
                const bool bytes = attribute.format == VertexFormat::Unorm8x4 || attribute.format == VertexFormat::Uint8x4;
                const uint32_t component = bytes ? 1u : kFloatBytes;
                if (attribute.offset % component != 0 || layout.stride % component != 0) {
                    return std::unexpected(Format("the stride and the offsets of the {} layout must be multiples of the size of a component", what));
                }
            }
            if (layout.stride > kMaxStride) {
                return std::unexpected(Format("the stride of the {} layout is {} bytes, WebGL takes at most {}", what, layout.stride, kMaxStride));
            }
            return {};
        }

        WebGlPipeline::Attributes FindReadAttributes(const VertexLayout& layout, const ShaderInterface& declared) {
            WebGlPipeline::Attributes read;
            for (const uint32_t location : declared.vertexLocations) {
                if (const VertexAttribute* attribute = layout.FindAttribute(location)) {
                    read.list[read.count++] = *attribute;
                }
            }
            return read;
        }

        // Binds each block of @p program to the uniform binding of its slot. A block the description gives less than the program reads would
        // fail every draw
        GpuValidation BindBlocks(uint32_t program, const PipelineDesc& desc) {
            GLint blocks = 0;
            glGetProgramiv(program, GL_ACTIVE_UNIFORM_BLOCKS, &blocks);
            for (GLuint block = 0; block < static_cast<GLuint>(blocks); ++block) {
                Array<char, kNameBytes> name{};
                GLsizei length = 0;
                glGetActiveUniformBlockName(program, block, kNameBytes, &length, name.data());
                const StringView view(name.data(), static_cast<size_t>(length));
                if (!view.ends_with(kFrameBlockSuffix) && !view.ends_with(kDrawBlockSuffix)) {
                    return std::unexpected(Format("the program has a block of no constant slot: {}", view));
                }
                const ConstantsSlot slot = view.ends_with(kFrameBlockSuffix) ? ConstantsSlot::Frame : ConstantsSlot::Draw;
                GLint size = 0;
                glGetActiveUniformBlockiv(program, block, GL_UNIFORM_BLOCK_DATA_SIZE, &size);
                if (static_cast<uint32_t>(size) > desc.ConstantsSize(slot)) {
                    return std::unexpected(Format("the program reads {} bytes of the block {}, the description gives {}", size, view, desc.ConstantsSize(slot)));
                }
                glUniformBlockBinding(program, block, static_cast<GLuint>(+slot));
            }
            return {};
        }

        void BindSampler(uint32_t program, const char* name, uint32_t unit) {
            const GLint location = glGetUniformLocation(program, name);
            if (location >= 0) {
                glUniform1i(location, static_cast<GLint>(unit));
            }
        }

        // ES 3.00 has no binding numbers, so the textures are found by the names the shaders of the build give them
        void BindSamplers(uint32_t program, uint32_t textureSlots) {
            glUseProgram(program);
            BindSampler(program, "image", 0);
            BindSampler(program, "baseColor", 0);
            BindSampler(program, "shadowMap", 1);
            if (textureSlots > 0) {
                BindSampler(program, "normalMap", textureSlots - 1);  // it comes behind what the plain shader reads
            }
        }

    }  // namespace

    std::expected<IntrusivePtr<WebGlPipeline>, String> WebGlPipeline::Create(WebGlObjects& objects, const PipelineDesc& desc) {
        BE_PROFILE_SCOPE("WebGlPipeline::Create");
        if (const GpuValidation valid = ValidatePipelineDesc(desc); !valid) {
            return std::unexpected(Refusal(desc, valid.error()));
        }
        const Optional<WebGlShader> shader = FindWebGlShader(desc.shader);
        if (!shader) {
            return std::unexpected(Refusal(desc, "the build has no such shader"));
        }
        const ShaderInterface& declared = *shader->declared;
        if (const GpuValidation valid = ValidatePipelineShader(desc, declared); !valid) {
            return std::unexpected(Refusal(desc, valid.error()));
        }
        if (const GpuValidation valid = ValidateLayout("vertex", desc.vertexLayout); !valid) {
            return std::unexpected(Refusal(desc, valid.error()));
        }
        if (const GpuValidation valid = ValidateLayout("instance", desc.instanceLayout); !valid) {
            return std::unexpected(Refusal(desc, valid.error()));
        }

        const std::expected<uint32_t, String> program = LinkWebGlProgram(shader->sources);
        if (!program) {
            return std::unexpected(Refusal(desc, program.error()));
        }
        if (const GpuValidation bound = BindBlocks(*program, desc); !bound) {
            glDeleteProgram(*program);
            return std::unexpected(Refusal(desc, bound.error()));
        }
        BindSamplers(*program, declared.textureSlots);
        WebGlHandles handles;
        handles.program = *program;
        return New<WebGlPipeline>(desc, declared.textureSlots, FindReadAttributes(desc.vertexLayout, declared), objects, handles);
    }

}  // namespace BECore
