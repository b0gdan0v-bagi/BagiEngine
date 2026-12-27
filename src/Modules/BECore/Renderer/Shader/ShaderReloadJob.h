#pragma once

#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <BECore/Renderer/Shader/CompiledShader.h>
#include <BECore/Renderer/Shader/ShaderCompile.h>
#include <BECore/Renderer/Shader/ShaderWorkFolder.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/PassKey.h>
#include <expected>

namespace BECore {

    class ShaderCache;
    class ShaderLibrary;

    /// The compile of one shader, prepared on the main thread (`ShaderLibrary::PrepareReload`) to run on any thread: it holds copies of every
    /// input and a work folder of its own, and reads nothing of the library. The cache outlives it
    class ShaderReloadJob {
    public:
        ShaderReloadJob(PassKey<ShaderLibrary>, ShaderId id, String descriptorFile, String descriptorText, ShaderCompileRequest request, ShaderCache* cache, ShaderWorkFolder workFolder)
            : _id(id), _descriptorFile(std::move(descriptorFile)), _descriptorText(std::move(descriptorText)), _request(std::move(request)), _cache(cache), _workFolder(std::move(workFolder)) {}

        ShaderReloadJob(ShaderReloadJob&&) noexcept = default;
        ShaderReloadJob& operator=(ShaderReloadJob&&) noexcept = default;
        ShaderReloadJob(const ShaderReloadJob&) = delete;
        ShaderReloadJob& operator=(const ShaderReloadJob&) = delete;

        [[nodiscard]] ShaderId GetId() const {
            return _id;
        }

        /// The compiled shader, or the findings, each starting with the virtual path of the descriptor; @p toolDidNotRun, when not null, is set as
        /// `ShaderCompileRequest::toolDidNotRun` says
        [[nodiscard]] std::expected<CompiledShader, Vector<String>> Run(bool* toolDidNotRun = nullptr) const;

    private:
        ShaderId _id;
        String _descriptorFile;
        String _descriptorText;
        ShaderCompileRequest _request;
        ShaderCache* _cache = nullptr;
        ShaderWorkFolder _workFolder;
    };

}  // namespace BECore
