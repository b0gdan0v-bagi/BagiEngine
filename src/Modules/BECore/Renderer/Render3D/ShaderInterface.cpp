#include "ShaderInterface.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>

namespace BECore {

    Optional<ShaderInterface> FindShaderInterface(ShaderId id) {
        const CompiledShader* shader = CoreManager::GetShaderLibrary().Resolve(id);
        if (shader == nullptr) {
            return {};
        }
        return shader->reflection.ToInterface();
    }

}  // namespace BECore
