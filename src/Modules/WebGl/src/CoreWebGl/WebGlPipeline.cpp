#include "WebGlPipeline.h"

#include <BECore/Renderer/Gpu/GpuValidation.h>
#include <BECore/Renderer/Shader/GlslEsProgram.h>
#include <CoreWebGl/WebGlProgram.h>
#include <CoreWebGl/WebGlShaderTable.h>
#include <GLES3/gl3.h>

namespace BECore {

    namespace {

        constexpr GLsizei kNameBytes = 128;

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
                const ConstantsSlot slot = GlslEsBlockSlot(view);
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

        // ES 3.00 has no binding numbers, so the textures are found by the names the shader gives them
        void BindSamplers(uint32_t program, Span<const String> textureNames) {
            glUseProgram(program);
            for (uint32_t slot = 0; slot < textureNames.size(); ++slot) {
                BindSampler(program, textureNames[slot].c_str(), slot);
            }
            BindSampler(program, "jointColumns", kWebGlStorageUnit);  // the storage block, no texture slot
        }

    }  // namespace

    std::expected<IntrusivePtr<WebGlPipeline>, String> WebGlPipeline::Create(WebGlObjects& objects, const PipelineDesc& desc) {
        BE_PROFILE_SCOPE("WebGlPipeline::Create");
        if (const GpuValidation valid = ValidatePipelineDesc(desc); !valid) {
            return std::unexpected(PipelineRefusal("WebGL", desc, valid.error()));
        }
        const Optional<WebGlShader> shader = FindWebGlShader(desc.shader);
        if (!shader) {
            return std::unexpected(PipelineRefusal("WebGL", desc, "the shader library has no GlslEs program for it: no layer has the shader, or no cook made its GlslEs form"));
        }
        const ShaderInterface& declared = shader->declared;
        if (const GpuValidation valid = ValidatePipelineShader(desc, declared); !valid) {
            return std::unexpected(PipelineRefusal("WebGL", desc, valid.error()));
        }

        const std::expected<uint32_t, String> program = LinkWebGlProgram(shader->sources);
        if (!program) {
            return std::unexpected(PipelineRefusal("WebGL", desc, program.error()));
        }
        if (const GpuValidation bound = BindBlocks(*program, desc); !bound) {
            glDeleteProgram(*program);
            return std::unexpected(PipelineRefusal("WebGL", desc, bound.error()));
        }
        BindSamplers(*program, shader->textureNames);
        WebGlHandles handles;
        handles.program = *program;
        return New<WebGlPipeline>(desc, declared.textureSlots, FindReadAttributes(desc.vertexLayout, declared), FindReadAttributes(desc.instanceLayout, declared), objects, handles);
    }

}  // namespace BECore
