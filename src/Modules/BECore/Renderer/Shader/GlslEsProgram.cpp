#include "GlslEsProgram.h"

#include <BECore/Renderer/Shader/ShaderLibrary.h>

namespace BECore {

    namespace {

        /// The shader a depth-only program takes its fragment stage from
        struct Names {
            static constexpr auto emptyFragment = "EmptyFragment"_intern;
        };

        Optional<StringView> FindStageText(const CompiledShader& shader, ShaderStage stage) {
            const Vector<uint8_t>* blob = shader.blobs.Find(ShaderForm::GlslEs, stage);
            if (blob == nullptr || blob->empty()) {
                return {};
            }
            return StringView(reinterpret_cast<const char*>(blob->data()), blob->size());
        }

    }  // namespace

    Optional<GlslEsProgram> FindGlslEsProgram(ShaderLibrary& library, ShaderId id) {
        const CompiledShader* shader = library.Resolve(id);
        if (shader == nullptr) {
            return {};
        }
        const ShaderInterface declared = shader->reflection.ToInterface();
        const Optional<StringView> vertex = FindStageText(*shader, ShaderStage::Vertex);
        const CompiledShader* fragmentOwner = declared.fragmentStage ? shader : library.Resolve(ShaderId(Names::emptyFragment));
        const Optional<StringView> fragment = fragmentOwner != nullptr ? FindStageText(*fragmentOwner, ShaderStage::Fragment) : Optional<StringView>{};
        if (!vertex || !fragment) {
            LOG_ERROR("Shader '{}' has no GlslEs {} stage: the form is made by a cook, a desktop run does not make it", id.ToStringView(), vertex ? "Fragment" : "Vertex");
            return {};
        }
        return GlslEsProgram{.declared = declared, .vertex = *vertex, .fragment = *fragment};
    }

}  // namespace BECore
