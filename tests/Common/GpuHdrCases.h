#pragma once

// A second colour format of the device: a Rgba16Float target that a pass draws into without clipping and a later pass samples. The tests of the
// GPU backends call these cases, so they expect the same pixels of each; every case takes a started backend with a back buffer of
// GpuHdr::kWidth x kHeight. The two shaders are the ones a game could ship (GpuGameShaderCases.h).

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Renderer/GeometryVertex.h>
#include <BECore/Renderer/Gpu/GpuPainter2D.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <Common/FrameCapture.h>
#include <Common/GpuGameShaderCases.h>
#include <Common/GpuQuads.h>
#include <Common/LogRecorder.h>
#include <cstddef>
#include <cstdint>
#include <gtest/gtest.h>

namespace BECore::Tests::GpuHdr {

    inline constexpr uint32_t kWidth = 64;
    inline constexpr uint32_t kHeight = 48;
    // Of the float target: another size than the back buffer's
    inline constexpr uint32_t kTargetSize = 32;

    // Above 1 in two channels: an 8-bit target would clip them, a float one keeps them
    inline constexpr Vec4 kScene{4.0f, 2.0f, 0.5f, 1.0f};
    inline constexpr float kExposure = 0.125f;

    inline const Color kBackground{40, 90, 200, 255};

    inline constexpr StringView kResolveDescriptor = R"(<Shader source="HdrResolve.slang" vertexEntry="vsMain" fragmentEntry="fsMain"/>)";

    // The float target at texture slot 0, scaled by the Frame block's x: what a tonemap pass is, without the operator
    inline constexpr StringView kResolveSource = R"(#include "ShaderBindings.slangh"

struct FrameConstants {
    float4 scale;
};

BAGI_FRAME_BLOCK ConstantBuffer<FrameConstants> frame;
BAGI_TEXTURE(0) Sampler2D source;

struct VertexInput {
    [[vk::location(0)]] float2 position : POSITION;
};

struct VertexOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] float2 uv : TEXCOORD0;
};

[shader("vertex")]
VertexOutput vsMain(VertexInput input) {
    VertexOutput output;
    output.position = float4(input.position, 0.0, 1.0);
    output.uv = input.position * 0.5 + 0.5;
    return output;
}

[shader("fragment")]
float4 fsMain(VertexOutput input) : SV_Target {
    return float4(source.Sample(input.uv).rgb * frame.scale.x, 1.0);
}
)";

    /// The layer of GpuGameShaderCases.h (`GameSolid`: a flat colour) with `HdrResolve` added
    class HdrShaderLayer {
    public:
        HdrShaderLayer() {
            _layer.WriteShaderFile("HdrResolve.shader", kResolveDescriptor);
            _layer.WriteShaderFile("HdrResolve.slang", kResolveSource);
            CoreManager::GetShaderLibrary().Refresh();
        }

        [[nodiscard]] bool Mounted() const {
            return _layer.mounted;
        }

    private:
        GpuGameShader::GameShaderLayer _layer;
    };

    /// One triangle that covers a whole target, in clip space
    inline constexpr Array<float, 6> kFullScreenTriangle{-1.0f, -1.0f, 3.0f, -1.0f, -1.0f, 3.0f};

    /// The shaders of the layer as pipelines: the flat colour into a pass of @p solidFormat, the resolve into one of the back buffer
    struct Pipelines {
        Pipelines(IGpuDevice& gpu, ColorFormat solidFormat) {
            PipelineDesc solidDesc = GpuGameShader::MakeGameSolidPipelineDesc("GameSolid"_intern);
            solidDesc.colorFormat = solidFormat;
            solid = Make(gpu, solidDesc);
            resolve = Make(gpu, GpuGameShader::MakeGameSolidPipelineDesc("HdrResolve"_intern));
        }

        static IntrusivePtr<IGpuPipeline> Make(IGpuDevice& gpu, const PipelineDesc& desc) {
            std::expected<IntrusivePtr<IGpuPipeline>, String> made = gpu.CreatePipeline(desc);
            EXPECT_TRUE(made.has_value()) << made.error().c_str();
            return made ? std::move(*made) : IntrusivePtr<IGpuPipeline>();
        }

        IntrusivePtr<IGpuPipeline> solid;
        IntrusivePtr<IGpuPipeline> resolve;
    };

    /// Inside a pass: the triangle over the whole target in the flat colour @p color
    inline void DrawFlat(IGpuDevice& gpu, IGpuPipeline& pipeline, const Vec4& color) {
        const Array<uint32_t, 3> indices{0, 1, 2};
        gpu.SetPipeline(pipeline);
        gpu.SetConstants(ConstantsSlot::Frame, BytesOf(color));
        gpu.SetFrameGeometry({reinterpret_cast<const std::byte*>(kFullScreenTriangle.data()), sizeof(kFullScreenTriangle)}, indices);
        gpu.DrawIndexed(static_cast<uint32_t>(indices.size()), 0, 0);
    }

    /// Inside a pass: the triangle over the whole output, with the colour of slot 0 times @p exposure
    inline void DrawResolve(IGpuDevice& gpu, IGpuPipeline& pipeline, IRenderTarget& source, float exposure) {
        gpu.SetPipeline(pipeline);
        gpu.SetTargetTexture(0, source);
        DrawFlat(gpu, pipeline, Vec4{exposure, 0.0f, 0.0f, 0.0f});
    }

    inline PassDesc PassOn(IRenderTarget* target, PassLoadOp loadOp) {
        PassDesc pass;
        pass.target = target;
        pass.colorLoadOp = loadOp;
        return pass;
    }

    /// The colour the output shows for a linear colour of the target scaled by the exposure
    inline Color Shown(const Vec4& linear) {
        return {LinearToSrgb(linear.x * kExposure), LinearToSrgb(linear.y * kExposure), LinearToSrgb(linear.z * kExposure), 255};
    }

    /// The device answers for the second format, and the target says which one it is
    inline void ExpectTheDeviceToDrawIntoAFloatTarget(IRenderer& backend) {
        IGpuDevice* gpu = backend.GetGpuDevice();
        ASSERT_NE(gpu, nullptr);
        EXPECT_TRUE(gpu->SupportsColorFormat(ColorFormat::Output));
        ASSERT_TRUE(gpu->SupportsColorFormat(ColorFormat::Rgba16Float));
        const IntrusivePtr<IRenderTarget> target = backend.CreateColorTarget(kTargetSize, kTargetSize, ColorFormat::Rgba16Float);
        ASSERT_TRUE(target);
        EXPECT_EQ(target->GetColorFormat(), ColorFormat::Rgba16Float);
        EXPECT_EQ(target->GetWidth(), kTargetSize);
        EXPECT_EQ(target->GetHeight(), kTargetSize);
        EXPECT_EQ(target->GetImGuiTextureId(), nullptr);
        EXPECT_FALSE(backend.CreateColorTarget(0, kTargetSize, ColorFormat::Rgba16Float));
        EXPECT_EQ(backend.CreateRenderTarget(kTargetSize, kTargetSize)->GetColorFormat(), ColorFormat::Output);
    }

    /// The colour the 3D pass finds under it: the frame's on the back buffer, the one of Clear() on a bound target, and the frame's again after it
    inline void ExpectTheOutputClearColorToFollowTheFrameAndTheBoundTarget(IRenderer& backend) {
        const Color cleared{10, 200, 90, 255};
        const IntrusivePtr<IRenderTarget> target = backend.CreateRenderTarget(kTargetSize, kTargetSize);
        ASSERT_TRUE(target);
        const auto expectColor = [](const Color& got, const Color& wanted) {
            EXPECT_EQ(got.r, wanted.r);
            EXPECT_EQ(got.g, wanted.g);
            EXPECT_EQ(got.b, wanted.b);
            EXPECT_EQ(got.a, wanted.a);
        };
        backend.BeginFrame(kBackground);
        expectColor(backend.GetOutputClearColor(), kBackground);
        backend.Clear(cleared);
        backend.SetRenderTarget(target.Get());
        expectColor(backend.GetOutputClearColor(), cleared);
        backend.UnsetRenderTarget();
        expectColor(backend.GetOutputClearColor(), kBackground);
        backend.Present();
    }

    /// A float target is sampled by the engine's own sprite shader, so a backend that has no shader tool (a page) shows the sampling too: the
    /// output encodes the linear colour the target was cleared to and shows the bytes it came from
    inline void ExpectAFloatTargetToBeSampledByTheSpriteShader(IRenderer& backend) {
        IGpuDevice* gpu = backend.GetGpuDevice();
        ASSERT_NE(gpu, nullptr);
        ASSERT_TRUE(gpu->SupportsColorFormat(ColorFormat::Rgba16Float));
        const IntrusivePtr<IRenderTarget> target = backend.CreateColorTarget(kTargetSize, kTargetSize, ColorFormat::Rgba16Float);
        ASSERT_TRUE(target);
        std::expected<IntrusivePtr<IGpuPipeline>, String> sprite = gpu->CreatePipeline(GpuPainter2D::MakePipelineDesc(BlendMode::Alpha));
        ASSERT_TRUE(sprite.has_value()) << sprite.error().c_str();

        const Color white{255, 255, 255, 255};
        const float right = static_cast<float>(kWidth);
        const float bottom = static_cast<float>(kHeight);
        const Array<GeometryVertex, 4> corners{GeometryVertex{0.0f, 0.0f, white, 0.0f, 0.0f}, GeometryVertex{right, 0.0f, white, 1.0f, 0.0f}, GeometryVertex{right, bottom, white, 1.0f, 1.0f},
                                               GeometryVertex{0.0f, bottom, white, 0.0f, 1.0f}};
        const Array<uint32_t, 6> indices{0, 1, 2, 0, 2, 3};
        const Draw2DConstants constants = GpuPainter2D::MakeConstants(kWidth, kHeight, true);
        const Color stored{200, 100, 50, 255};

        const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
            PassDesc fill = PassOn(target.Get(), PassLoadOp::Clear);
            fill.clearColor = stored;
            gpu->BeginPass(fill);
            gpu->EndPass();
            gpu->BeginPass(PassOn(nullptr, PassLoadOp::Load));
            gpu->SetPipeline(**sprite);
            gpu->SetTargetTexture(0, *target);
            gpu->SetConstants(ConstantsSlot::Frame, BytesOf(constants));
            gpu->SetFrameGeometry(BytesOf(corners), indices);
            gpu->DrawIndexed(static_cast<uint32_t>(indices.size()), 0, 0);
            gpu->EndPass();
        });
        ExpectPixel(image, 1, 1, stored);
        ExpectPixel(image, kWidth / 2, kHeight / 2, stored);
        ExpectPixel(image, kWidth - 2, kHeight - 2, stored);
    }

    /// Pass 1 writes a colour above 1 into the float target, pass 2 samples it into the output: nothing was clipped in between
    inline void ExpectAFloatTargetToKeepWhatAnEightBitOneClips(IRenderer& backend) {
        const HdrShaderLayer layer;
        ASSERT_TRUE(layer.Mounted());
        IGpuDevice* gpu = backend.GetGpuDevice();
        ASSERT_NE(gpu, nullptr);
        ASSERT_TRUE(gpu->SupportsColorFormat(ColorFormat::Rgba16Float));
        const IntrusivePtr<IRenderTarget> target = backend.CreateColorTarget(kTargetSize, kTargetSize, ColorFormat::Rgba16Float);
        ASSERT_TRUE(target);
        const Pipelines pipelines(*gpu, ColorFormat::Rgba16Float);
        ASSERT_TRUE(pipelines.solid && pipelines.resolve);

        const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
            gpu->BeginPass(PassOn(target.Get(), PassLoadOp::Clear));
            DrawFlat(*gpu, *pipelines.solid, kScene);
            gpu->EndPass();
            gpu->BeginPass(PassOn(nullptr, PassLoadOp::Load));
            DrawResolve(*gpu, *pipelines.resolve, *target, kExposure);
            gpu->EndPass();
        });
        // An 8-bit target would have kept (1, 1, 0.5), and the output would be (99, 99, 70)
        const Color wanted = Shown(kScene);
        ExpectPixel(image, 1, 1, wanted);
        ExpectPixel(image, kWidth / 2, kHeight / 2, wanted);
        ExpectPixel(image, kWidth - 2, kHeight - 2, wanted);
    }

    /// A pipeline of one format is refused in a pass of the other, with a message that names both, and the pass keeps what it had
    inline void ExpectAPipelineOfTheOtherFormatToBeRefused(IRenderer& backend) {
        const HdrShaderLayer layer;
        ASSERT_TRUE(layer.Mounted());
        IGpuDevice* gpu = backend.GetGpuDevice();
        ASSERT_NE(gpu, nullptr);
        ASSERT_TRUE(gpu->SupportsColorFormat(ColorFormat::Rgba16Float));
        const IntrusivePtr<IRenderTarget> target = backend.CreateColorTarget(kTargetSize, kTargetSize, ColorFormat::Rgba16Float);
        ASSERT_TRUE(target);
        const Pipelines pipelines(*gpu, ColorFormat::Rgba16Float);
        ASSERT_TRUE(pipelines.solid && pipelines.resolve);
        const Vec4 orange = ColorToLinear(Color{220, 120, 30, 255});

        const LogRecorder log;
        const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
            // The resolve pipeline is made for the output, not for the float target: its draw is dropped, and the target stays black
            gpu->BeginPass(PassOn(target.Get(), PassLoadOp::Clear));
            DrawFlat(*gpu, *pipelines.resolve, orange);
            gpu->EndPass();
            // The float pipeline in a pass on the output: dropped too, so the output keeps the colour of the frame
            gpu->BeginPass(PassOn(nullptr, PassLoadOp::Load));
            DrawFlat(*gpu, *pipelines.solid, orange);
            gpu->EndPass();
            gpu->BeginPass(PassOn(nullptr, PassLoadOp::Load));
            DrawResolve(*gpu, *pipelines.resolve, *target, kExposure);
            gpu->EndPass();
        });
        LogEvent::Flush();
        EXPECT_NE(log.Find(LogLevel::Error, {"color format", "Output", "Rgba16Float"}), nullptr);
        ExpectPixel(image, kWidth / 2, kHeight / 2, Color{0, 0, 0, 255});
    }

    /// What no pass wrote and the target the open pass draws into are not sampled: the call is dropped and logged. It needs no shader, so a
    /// backend that cannot compile one (a page) runs it too
    inline void ExpectATargetNothingWroteOrThePassOwnNotToBeSampled(IRenderer& backend) {
        IGpuDevice* gpu = backend.GetGpuDevice();
        ASSERT_NE(gpu, nullptr);
        ASSERT_TRUE(gpu->SupportsColorFormat(ColorFormat::Rgba16Float));
        const IntrusivePtr<IRenderTarget> unwritten = backend.CreateColorTarget(kTargetSize, kTargetSize, ColorFormat::Rgba16Float);
        const IntrusivePtr<IRenderTarget> drawnInto = backend.CreateColorTarget(kTargetSize, kTargetSize, ColorFormat::Rgba16Float);
        ASSERT_TRUE(unwritten && drawnInto);

        const LogRecorder log;
        const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
            gpu->BeginPass(PassOn(nullptr, PassLoadOp::Load));
            gpu->SetTargetTexture(0, *unwritten);
            gpu->EndPass();
            gpu->BeginPass(PassOn(drawnInto.Get(), PassLoadOp::Clear));
            gpu->SetTargetTexture(0, *drawnInto);
            gpu->EndPass();
        });
        LogEvent::Flush();
        EXPECT_NE(log.Find(LogLevel::Error, {"SetTargetTexture", "no earlier pass"}), nullptr);
        ExpectPixel(image, kWidth / 2, kHeight / 2, kBackground);
    }

}  // namespace BECore::Tests::GpuHdr
