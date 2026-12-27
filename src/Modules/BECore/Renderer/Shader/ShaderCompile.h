#pragma once

#include <BECore/Renderer/Shader/ShaderBlobs.h>
#include <BECore/Renderer/Shader/ShaderDescriptor.h>
#include <BECore/Renderer/Shader/ShaderForms.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    /// The tools of the compile, as `FindShaderTool` gives them; `spirvCross` is read only when the GLSL ES form is asked for
    struct ShaderToolPaths {
        String slangc;
        String spirvCross;
    };

    struct ShaderCompileRequest {
        ShaderDescriptor descriptor;
        /// The real path of the `.slang` file the descriptor names
        String sourcePath;
        /// Every layer's `config/shaders`, the top layer first. A file of an upper folder wins for every `#include` in `CompileShader`, which
        /// compiles from copies when `slangc`'s own order (beside the including file first) would not give that (`ShaderSourceView.h`)
        Vector<String> includeFolders;
        ShaderToolPaths tools;
        /// A folder that exists and is this compile's alone while it runs: the tools write their output there, and the compile removes every file it made
        String workFolder;
        Vector<ShaderForm> forms{kAllShaderForms.begin(), kAllShaderForms.end()};
        /// Off leaves `#line`, which names the source files by path, out of the text forms
        bool lineDirectives = true;
        /// When not null, set true by a run of a tool that did not start or did not end: it says nothing about the shader, so it may be tried again
        bool* toolDidNotRun = nullptr;
    };

    /**
     * @brief Compiles one shader into the forms asked for, one `slangc` run per form and stage (and one `spirv-cross` run per stage of GLSL ES)
     *
     * The arguments of each form are those of the CMake steps (`ShaderForms.h`). On the first failure it stops: the error names the form, the
     * stage and the tool's own message, and no file of the compile is left in the work folder, whatever the outcome.
     */
    [[nodiscard]] std::expected<ShaderBlobs, String> CompileShaderForms(const ShaderCompileRequest& request);

}  // namespace BECore
