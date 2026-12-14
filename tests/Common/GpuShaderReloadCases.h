#pragma once

// A shader of the engine rewritten while a backend runs: what the backend draws follows, and a broken rewrite changes nothing

#include <BECore/Renderer/Shader/ShaderCache.h>
#include <Common/GpuGameShaderCases.h>

namespace BECore::Tests::GpuShaderReload {

    /// The 2D shader with the interface of the engine's that gives every pixel the colour written for `{}`
    inline constexpr StringView kDraw2DOfOneColor = R"(#include "ShaderBindings.slangh"

struct FrameConstants {{
    float4x4 projection;
    float4 options;
}};

BAGI_FRAME_BLOCK ConstantBuffer<FrameConstants> frame;
BAGI_TEXTURE(0) Sampler2D image;

struct VertexInput {{
    [[vk::location(0)]] float2 position : POSITION;
    [[vk::location(1)]] float4 color : COLOR0;
    [[vk::location(2)]] float2 uv : TEXCOORD0;
}};

struct VertexOutput {{
    float4 position : SV_Position;
    [[vk::location(0)]] float4 color : COLOR0;
    [[vk::location(1)]] float2 uv : TEXCOORD0;
}};

[shader("vertex")]
VertexOutput vsMain(VertexInput input) {{
    VertexOutput output;
    output.position = mul(frame.projection, float4(input.position, 0.0, 1.0));
    output.color = input.color * frame.options.x;
    output.uv = input.uv;
    return output;
}}

[shader("fragment")]
float4 fsMain(VertexOutput input) : SV_Target {{
    return {} + 0.0 * image.Sample(input.uv) * input.color;
}}
)";

    /// What a reload does, on this thread
    inline bool ReloadShader(ShaderId id) {
        ShaderLibrary& library = CoreManager::GetShaderLibrary();
        auto job = library.PrepareReload(id);
        if (!job) {
            library.ReportProblem(id, std::move(job.error()));
            return false;
        }
        auto compiled = job->Run();
        if (!compiled) {
            library.ReportProblem(id, std::move(compiled.error()));
            return false;
        }
        library.Replace(std::move(*compiled));
        return true;
    }

    inline void ExpectARewrittenShaderOfTheEngineToBeDrawn(IRenderer& backend) {
        const Optional<ShaderToolPaths> tools = FindShaderToolPaths();
        if (!tools || tools->spirvCross.empty()) {
            GTEST_SKIP() << "slangc or spirv-cross is not installed";
        }
        const GpuGameShader::GameShaderLayer layer;
        ASSERT_TRUE(layer.mounted);
        const Color drawn{200, 60, 40, 255};
        const Color rewritten{0, 255, 0, 255};
        const auto draw = [&] { return CaptureFrame(backend, GpuPass::kBackground, [&] { backend.DrawFilledRect(0.0f, 0.0f, 8.0f, 8.0f, drawn); }); };
        ExpectPixel(draw(), 4, 4, drawn);

        layer.WriteShaderFile("Draw2D.slang", Format(kDraw2DOfOneColor, "float4(0.0, 1.0, 0.0, 1.0)"));
        ASSERT_TRUE(ReloadShader("Draw2D"_intern));
        ExpectPixel(draw(), 4, 4, rewritten);

        layer.WriteShaderFile("Draw2D.slang", Format(kDraw2DOfOneColor, "float4(undefinedThing, 1.0, 0.0, 1.0)"));
        EXPECT_FALSE(ReloadShader("Draw2D"_intern));
        ExpectPixel(draw(), 4, 4, rewritten);
    }

}  // namespace BECore::Tests::GpuShaderReload
