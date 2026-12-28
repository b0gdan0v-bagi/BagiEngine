#include "ShaderReloadJob.h"

#include <BECore/Renderer/Shader/ShaderCache.h>

namespace BECore {

    std::expected<CompiledShader, Vector<String>> ShaderReloadJob::Run(bool* toolDidNotRun) const {
        ShaderCompileRequest request = _request;
        request.toolDidNotRun = toolDidNotRun;
        std::expected<CompiledShader, String> compiled = CompileShaderCached(_cache, _id.ToStringView(), _descriptorText, request);
        if (!compiled) {
            return std::unexpected(Vector<String>{Format("{}: {}", _descriptorFile, compiled.error())});
        }
        return std::move(*compiled);
    }

}  // namespace BECore
