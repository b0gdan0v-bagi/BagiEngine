#include "WebGlShaderTable.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/Shader/GlslEsProgram.h>

namespace BECore {

    namespace {

        struct Names {
            static constexpr auto imGui = "ImGui"_intern;
        };

    }  // namespace

    Optional<WebGlShader> FindWebGlShader(ShaderId id) {
        const Optional<GlslEsProgram> program = FindGlslEsProgram(CoreManager::GetShaderLibrary(), id);
        if (!program) {
            return {};
        }
        return WebGlShader{program->declared, {program->vertex, program->fragment}};
    }

    Optional<WebGlShaderSources> GetWebGlImGuiShaderSources() {
        const Optional<WebGlShader> shader = FindWebGlShader(ShaderId(Names::imGui));
        if (!shader) {
            return {};
        }
        return shader->sources;
    }

}  // namespace BECore
