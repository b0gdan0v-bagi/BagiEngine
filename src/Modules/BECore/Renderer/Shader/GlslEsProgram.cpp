#include "GlslEsProgram.h"

#include <BECore/Renderer/Shader/BackendShaderIds.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>

namespace BECore {

    Optional<GlslEsProgram> FindGlslEsProgram(ShaderLibrary& library, ShaderId id) {
        const CompiledShader* shader = library.Resolve(id);
        if (shader == nullptr) {
            return {};
        }
        const ShaderInterface declared = shader->reflection.ToInterface();
        const StringView vertex = shader->blobs.Text(ShaderForm::GlslEs, ShaderStage::Vertex);
        const CompiledShader* fragmentOwner = declared.fragmentStage ? shader : library.Resolve(ShaderId(BackendShaderIds::emptyFragment));
        const StringView fragment = fragmentOwner != nullptr ? fragmentOwner->blobs.Text(ShaderForm::GlslEs, ShaderStage::Fragment) : StringView();
        if (vertex.empty() || fragment.empty()) {
            LOG_ERROR("Shader '{}' has no GlslEs {} stage: the form is made by a cook, a desktop run does not make it", id.ToStringView(), vertex.empty() ? "Vertex" : "Fragment");
            return {};
        }
        return GlslEsProgram{.declared = declared, .vertex = vertex, .fragment = fragment};
    }

}  // namespace BECore
