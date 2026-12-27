#pragma once

#include <BECore/Renderer/Shader/ShaderBlobs.h>
#include <BECore/Renderer/Shader/ShaderCompile.h>
#include <BECore/Renderer/Shader/ShaderReflection.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    /// A shader ready for a backend: its name (the file stem of its descriptor), the interface it declares and its code in every form that was made
    struct CompiledShader {
        String name;
        ShaderReflection reflection;
        ShaderBlobs blobs;

        [[nodiscard]] bool operator==(const CompiledShader&) const = default;
    };

    /// `ReflectShader` and `CompileShaderForms` of one request, over the files of a `ShaderSourceView`; a shader whose interface cannot be read is
    /// not a compiled one, and an error names the real files
    [[nodiscard]] std::expected<CompiledShader, String> CompileShader(StringView name, const ShaderCompileRequest& request);

}  // namespace BECore
