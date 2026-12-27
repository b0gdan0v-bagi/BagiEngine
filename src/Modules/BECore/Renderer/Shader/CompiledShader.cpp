#include "CompiledShader.h"

#include <BECore/Renderer/Shader/ShaderSourceView.h>
#include <BECore/Renderer/Shader/WgslRewrite.h>

namespace BECore {

    namespace {

        std::expected<CompiledShader, String> CompileRead(StringView name, const ShaderCompileRequest& request) {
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

    }  // namespace

    std::expected<CompiledShader, String> CompileShader(StringView name, const ShaderCompileRequest& request) {
        ShaderSourceView view(request);
        if (auto opened = view.Open(); !opened) {
            return std::unexpected(std::move(opened.error()));
        }
        auto compiled = CompileRead(name, view.Request());
        if (!compiled) {
            return std::unexpected(view.NameRealFiles(std::move(compiled.error())));
        }
        return compiled;
    }

}  // namespace BECore
