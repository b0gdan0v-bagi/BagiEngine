#include "CompiledShader.h"

#include <BECore/Renderer/Shader/WgslRewrite.h>

namespace BECore {

    std::expected<CompiledShader, String> CompileShader(StringView name, const ShaderCompileRequest& request) {
        auto reflection = ReflectShader(request);
        if (!reflection) {
            return std::unexpected(std::move(reflection.error()));
        }
        auto blobs = CompileShaderForms(request);
        if (!blobs) {
            return std::unexpected(std::move(blobs.error()));
        }
        for (const ShaderStage stage : {ShaderStage::Vertex, ShaderStage::Fragment}) {
            const StringView wgsl = blobs->Text(ShaderForm::Wgsl, stage);
            if (wgsl.empty()) {
                continue;
            }
            String rewritten = DropWgslStrayInterpolation(wgsl);
            if (stage == ShaderStage::Vertex) {
                auto placed = SetWgslVertexLocations(rewritten, {reflection->vertexLocations.data(), reflection->vertexLocations.size()});
                if (!placed) {
                    return std::unexpected(Format("Wgsl Vertex stage of {}: {}", name, placed.error()));
                }
                rewritten = std::move(*placed);
            }
            blobs->Set(ShaderForm::Wgsl, stage, Vector<uint8_t>(rewritten.begin(), rewritten.end()));
        }
        return CompiledShader{String(name), std::move(*reflection), std::move(*blobs)};
    }

}  // namespace BECore
