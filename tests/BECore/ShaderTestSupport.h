#pragma once

#include <BECore/File/Path.h>
#include <BECore/Renderer/Shader/ShaderCompile.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/ToolProcess.h>
#include <Common/CookTestSupport.h>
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

    /// A shader of the tests' own, so a content test depends on no engine shader: a frame block and one vertex input (the second form adds a second one)
    inline constexpr StringView kTinyDescriptor = R"(<Shader source="Tiny.slang" vertexEntry="vsMain" fragmentEntry="fsMain"/>)";

    inline String TinySource(bool withUv) {
        return Format(R"(#include "ShaderBindings.slangh"

struct FrameConstants {{ float4x4 projection; }};
BAGI_FRAME_BLOCK ConstantBuffer<FrameConstants> frame;

struct VertexInput {{
    [[vk::location(0)]] float2 position : POSITION;
{}
}};
struct VertexOutput {{
    float4 position : SV_Position;
    [[vk::location(0)]] float4 color : COLOR0;
}};

[shader("vertex")]
VertexOutput vsMain(VertexInput input) {{
    VertexOutput output;
    output.position = mul(frame.projection, float4(input.position, 0.0, 1.0));
    output.color = float4(1.0, 1.0, 1.0, 1.0);
    return output;
}}

[shader("fragment")]
float4 fsMain(VertexOutput input) : SV_Target {{
    return input.color;
}}
)",
                      withUv ? "    [[vk::location(1)]] float2 uv : TEXCOORD0;" : "");
    }

    /// The binding macros of the engine's shaders as an include of the layer: what a content shader includes from a lower layer
    inline void WriteTinyBindings(const CookTestTree& tree, size_t layer) {
        tree.Write(layer, "shaders/ShaderBindings.slangh", ReadFile(EngineShaderFolder() / "ShaderBindings.slangh").c_str());
    }

}  // namespace BECore::Tests
