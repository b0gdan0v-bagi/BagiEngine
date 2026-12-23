#include "WgslProgram.h"

#include <BECore/Renderer/Shader/ShaderLibrary.h>

namespace BECore {

    Optional<WgslProgram> FindWgslProgram(ShaderLibrary& library, ShaderId id) {
        const CompiledShader* shader = library.Resolve(id);
        if (shader == nullptr) {
            return {};
        }
        const ShaderInterface declared = shader->reflection.ToInterface();
        const StringView vertex = shader->blobs.Text(ShaderForm::Wgsl, ShaderStage::Vertex);
        const StringView fragment = shader->blobs.Text(ShaderForm::Wgsl, ShaderStage::Fragment);
        if (vertex.empty() || (declared.fragmentStage && fragment.empty())) {
            LOG_ERROR("Shader '{}' has no Wgsl {} stage: the form is made by a cook, a desktop run does not make it", id.ToStringView(), vertex.empty() ? "Vertex" : "Fragment");
            return {};
        }
        return WgslProgram{.declared = declared, .vertex = vertex, .fragment = fragment};
    }

}  // namespace BECore
