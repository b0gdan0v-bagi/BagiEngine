#pragma once

#include <BECore/File/Path.h>
#include <BECore/Renderer/Shader/ShaderCompile.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/ToolProcess.h>
#include <Common/EngineEnvironment.h>
#include <Common/TempPath.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    /// The shader sources the engine's backends compile at build time
    inline Path EngineShaderFolder() {
        return Path(BagiContentRoots::kEngine) / "src/Modules/BECore/Renderer/Render3D/Shaders";
    }

    /// slangc and spirv-cross of this machine, looked up once; empty without slangc. A test that needs them skips itself, as the GPU tests do
    inline const Optional<ShaderToolPaths>& TestShaderTools() {
        static const Optional<ShaderToolPaths> tools = [] -> Optional<ShaderToolPaths> {
            Optional<String> slangc = FindShaderTool("slangc");
            if (!slangc) {
                return std::nullopt;
            }
            ShaderToolPaths paths;
            paths.slangc = std::move(*slangc);
            if (Optional<String> spirvCross = FindShaderTool("spirv-cross")) {
                paths.spirvCross = std::move(*spirvCross);
            }
            return paths;
        }();
        return tools;
    }

#define BAGI_SKIP_WITHOUT_SHADER_TOOLS()                                                                                                                                                               \
    if (!::BECore::Tests::TestShaderTools() || ::BECore::Tests::TestShaderTools()->spirvCross.empty()) {                                                                                               \
        GTEST_SKIP() << "slangc or spirv-cross is not installed";                                                                                                                                      \
    }                                                                                                                                                                                                  \
    static_assert(true)

    /// A request for @p source of the engine's shader folder (`Draw2D.slang`), compiled in @p workFolder
    inline ShaderCompileRequest MakeEngineShaderRequest(ShaderDescriptor descriptor, const String& workFolder) {
        ShaderCompileRequest request;
        request.sourcePath = String((EngineShaderFolder() / descriptor.source).View());
        request.includeFolders.emplace_back(EngineShaderFolder().View());
        request.tools = *TestShaderTools();
        request.workFolder = workFolder;
        request.descriptor = std::move(descriptor);
        return request;
    }

    inline ShaderDescriptor MakeDescriptor(StringView source, StringView vertexEntry, StringView fragmentEntry, Vector<String> defines = {}, Vector<String> webGlDefines = {}) {
        ShaderDescriptor descriptor;
        descriptor.source = String(source);
        descriptor.vertexEntry = String(vertexEntry);
        descriptor.fragmentEntry = String(fragmentEntry);
        descriptor.defines = std::move(defines);
        descriptor.webGlDefines = std::move(webGlDefines);
        return descriptor;
    }

}  // namespace BECore::Tests
