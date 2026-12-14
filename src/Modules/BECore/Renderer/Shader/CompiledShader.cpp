#include "CompiledShader.h"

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
        return CompiledShader{String(name), std::move(*reflection), std::move(*blobs)};
    }

}  // namespace BECore
