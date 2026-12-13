#include "WebGlShaderTable.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/Shader/BackendShaderIds.h>
#include <BECore/Renderer/Shader/GlslEsProgram.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>

namespace BECore {

    Optional<WebGlShader> FindWebGlShader(ShaderId id) {
        const Optional<GlslEsProgram> program = FindGlslEsProgram(CoreManager::GetShaderLibrary(), id);
        if (!program) {
            return {};
        }
        const CompiledShader& compiled = *CoreManager::GetShaderLibrary().Find(id);
        const Vector<String>& names = compiled.reflection.textureNames;
        return WebGlShader{program->declared, {program->vertex, program->fragment}, {names.data(), names.size()}};
    }

    Optional<WebGlShaderSources> GetWebGlImGuiShaderSources() {
        const Optional<WebGlShader> shader = FindWebGlShader(ShaderId(BackendShaderIds::imGui));
        if (!shader) {
            return {};
        }
        return shader->sources;
    }

}  // namespace BECore
