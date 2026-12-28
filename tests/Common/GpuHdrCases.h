#pragma once

// A second colour format of the device: a Rgba16Float target that a pass draws into without clipping and a later pass samples. The tests of the
// GPU backends call these cases, so they expect the same pixels of each; every case takes a started backend with a back buffer of
// GpuHdr::kWidth x kHeight. The two shaders are the ones a game could ship (GpuGameShaderCases.h).

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Math/Mat4.h>
#include <BECore/Renderer/GeometryVertex.h>
#include <BECore/Renderer/Gpu/GpuPainter2D.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Renderer/Render3D/Scene3D.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <Common/FrameCapture.h>
#include <Common/GpuGameShaderCases.h>
#include <Common/GpuLook.h>
#include <Common/GpuQuads.h>
#include <Common/LogRecorder.h>
#include <algorithm>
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

    /// A device that has no float target draws the picture straight and none of the post steps, which the cases cannot tell from a failure: it is one
    [[nodiscard]] inline bool DrawsIntoFloatTargets(IRenderer& backend) {
        IGpuDevice* gpu = backend.GetGpuDevice();
        return gpu != nullptr && gpu->SupportsColorFormat(ColorFormat::Rgba16Float);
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

    /// The 2D pipelines have the format of the back buffer, so a float target is refused as theirs
    inline void ExpectAFloatTargetNotToBeBoundForTheTwoDDraws(IRenderer& backend) {
        const IntrusivePtr<IRenderTarget> target = backend.CreateColorTarget(kTargetSize, kTargetSize, ColorFormat::Rgba16Float);
        ASSERT_TRUE(target);
        const LogRecorder log;
        backend.BeginFrame(kBackground);
        backend.SetRenderTarget(target.Get());
        // Still the back buffer
        EXPECT_EQ(backend.GetOutputWidth(), static_cast<float>(kWidth));
        backend.Present();
        LogEvent::Flush();
        EXPECT_NE(log.Find(LogLevel::Error, {"SetRenderTarget", "colour format"}), nullptr);
    }

    /// A target no pass wrote is not sampled: the call is dropped and logged. It needs no shader, so a backend that cannot compile one (a page)
    /// runs it too
    inline void ExpectATargetNothingWroteNotToBeSampled(IRenderer& backend) {
        IGpuDevice* gpu = backend.GetGpuDevice();
        ASSERT_NE(gpu, nullptr);
        ASSERT_TRUE(gpu->SupportsColorFormat(ColorFormat::Rgba16Float));
        const IntrusivePtr<IRenderTarget> unwritten = backend.CreateColorTarget(kTargetSize, kTargetSize, ColorFormat::Rgba16Float);
        ASSERT_TRUE(unwritten);

        const LogRecorder log;
        const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
            gpu->BeginPass(PassOn(nullptr, PassLoadOp::Load));
            gpu->SetTargetTexture(0, *unwritten);
            gpu->EndPass();
        });
        LogEvent::Flush();
        EXPECT_NE(log.Find(LogLevel::Error, {"SetTargetTexture", "no earlier pass"}), nullptr);
        ExpectPixel(image, kWidth / 2, kHeight / 2, kBackground);
    }

    /// The target the open pass draws into is not sampled. A backend logs one fault of a kind, so this needs a backend that has logged none
    inline void ExpectTheTargetOfTheOpenPassNotToBeSampled(IRenderer& backend) {
        IGpuDevice* gpu = backend.GetGpuDevice();
        ASSERT_NE(gpu, nullptr);
        ASSERT_TRUE(gpu->SupportsColorFormat(ColorFormat::Rgba16Float));
        const IntrusivePtr<IRenderTarget> drawnInto = backend.CreateColorTarget(kTargetSize, kTargetSize, ColorFormat::Rgba16Float);
        ASSERT_TRUE(drawnInto);

        const LogRecorder log;
        const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
            gpu->BeginPass(PassOn(drawnInto.Get(), PassLoadOp::Clear));
            gpu->SetTargetTexture(0, *drawnInto);
            gpu->EndPass();
        });
        LogEvent::Flush();
        EXPECT_NE(log.Find(LogLevel::Error, {"SetTargetTexture", "the target of the open pass"}), nullptr);
        ExpectPixel(image, kWidth / 2, kHeight / 2, kBackground);
    }

    // The tonemap chain of Renderer3D on pixels. Two quads face a camera that looks straight at them: one at the top left lit by a sun of
    // intensity 4, one at the bottom right lit dimly, so the picture is not uniform and a flipped row shows. The picture is 64 x 48.
    inline constexpr float kSunIntensity = 4.0f;
    inline constexpr float kCameraDistance = 8.0f;
    inline const Color kBrightTint{255, 200, 120, 255};
    inline const Color kDimTint{90, 90, 90, 255};
    inline const Vec2 kBrightCenter{-2.0f, 1.2f};
    inline const Vec2 kDimCenter{2.0f, -1.2f};
    inline const Vec2 kQuadHalf{1.3f, 1.0f};
    inline const Color kRectColor{220, 120, 30, 255};
    // Over the bright quad's lower right corner and the background beside it
    inline constexpr float kRectX = 20.0f;
    inline constexpr float kRectY = 18.0f;
    inline constexpr float kRectWidth = 16.0f;
    inline constexpr float kRectHeight = 10.0f;

    /// Stephen Hill's ACES fit, the reference of config/shaders/Tonemap.slang written again on the CPU: the sRGB to AP1 matrix, the RRT and ODT
    /// as a rational curve, the matrix back, clamped to 0..1
    inline Vec3 AcesFit(const Vec3& color) {
        const auto mix = [](const Array<float, 9>& m, const Vec3& v) { return Vec3{m[0] * v.x + m[1] * v.y + m[2] * v.z, m[3] * v.x + m[4] * v.y + m[5] * v.z, m[6] * v.x + m[7] * v.y + m[8] * v.z}; };
        const Array<float, 9> toAp1{0.59719f, 0.35458f, 0.04823f, 0.07600f, 0.90834f, 0.01566f, 0.02840f, 0.13383f, 0.83777f};
        const Array<float, 9> toSrgb{1.60475f, -0.53108f, -0.07367f, -0.10208f, 1.10813f, -0.00605f, -0.00327f, -0.07276f, 1.07602f};
        const Vec3 v = mix(toAp1, color);
        const auto curve = [](float x) { return (x * (x + 0.0245786f) - 0.000090537f) / (x * (0.983729f * x + 0.4329510f) + 0.238081f); };
        const Vec3 shaped = mix(toSrgb, Vec3{curve(v.x), curve(v.y), curve(v.z)});
        return {std::clamp(shaped.x, 0.0f, 1.0f), std::clamp(shaped.y, 0.0f, 1.0f), std::clamp(shaped.z, 0.0f, 1.0f)};
    }

    inline Color Encoded(const Vec3& linear) {
        return {LinearToSrgb(linear.x), LinearToSrgb(linear.y), LinearToSrgb(linear.z), 255};
    }

    /// The linear colour the sun of kSunIntensity gives the middle of the face of @p tint at @p center that looks at it, with the faint highlight
    /// the default material has, seen by the camera of ChainScene
    inline Vec3 Lit(const Color& tint, const Vec2& center) {
        const Vec4 surface = ColorToLinear(tint);
        const Vec3 facing{0.0f, 0.0f, 1.0f};
        const Vec3 toViewer = (Vec3{0.0f, 0.0f, kCameraDistance} - Vec3{center.x, center.y, 0.0f}).Normalized();
        const float specular = kSunIntensity * GpuLook::LightSpecular(facing, toViewer, facing);
        return Vec3{surface.x * kSunIntensity + specular, surface.y * kSunIntensity + specular, surface.z * kSunIntensity + specular};
    }

    /// The two quads and the sun, drawn by a Renderer3D that the case keeps across its pictures
    struct ChainScene {
        explicit ChainScene(IRenderer& backend) {
            if (IGpuDevice* device = backend.GetGpuDevice()) {
                quad = Mesh::Create(*device, QuadData(-1.0f, -1.0f, 1.0f, 1.0f, 0.0f), "quad"_intern);
            }
            EXPECT_TRUE(quad);
            scene.camera.position = Vec3{0.0f, 0.0f, kCameraDistance};
            scene.camera.fovYRadians = 0.8f;
            scene.light.direction = Vec3{0.0f, 0.0f, -1.0f};
            scene.light.intensity = kSunIntensity;
            scene.ambient.intensity = 0.0f;
            const auto place = [&](const Vec2& center, const Color& tint) {
                scene.instances.push_back(MeshInstance{quad.Get(), Material{{}, tint}, Mat4::Translation(Vec3{center.x, center.y, 0.0f}) * Mat4::Scale(Vec3{kQuadHalf.x, kQuadHalf.y, 1.0f})});
            };
            place(kBrightCenter, kBrightTint);
            place(kDimCenter, kDimTint);
        }

        /// One frame: the 3D pass, then a 2D rect that overlaps the bright quad
        PixelBuffer Capture(IRenderer& backend, Tonemap tonemap, float exposure) {
            scene.post.tonemap = tonemap;
            scene.post.exposure = exposure;
            return CaptureFrame(backend, kBackground, [&] {
                PassDesc pass;
                pass.colorLoadOp = PassLoadOp::Load;
                const std::expected<void, String> drawn = renderer3D.Render(backend, scene, pass);
                EXPECT_TRUE(drawn.has_value()) << drawn.error().c_str();
                backend.DrawFilledRect(kRectX, kRectY, kRectWidth, kRectHeight, kRectColor);
            });
        }

        /// The pixel that shows the middle of the quad at @p center
        [[nodiscard]] Vec2 PixelOf(const Vec2& center) const {
            const Vec3 ndc = Renderer3D::ViewProjection(scene.camera, static_cast<float>(kWidth) / static_cast<float>(kHeight)).TransformPoint(Vec3{center.x, center.y, 0.0f});
            return {(ndc.x * 0.5f + 0.5f) * static_cast<float>(kWidth), (0.5f - ndc.y * 0.5f) * static_cast<float>(kHeight)};
        }

        void ExpectFacesAndBackground(const PixelBuffer& image, const Color& bright, const Color& dim, const Color& background) const {
            const Vec2 brightAt = PixelOf(kBrightCenter);
            const Vec2 dimAt = PixelOf(kDimCenter);
            ExpectPixel(image, static_cast<uint32_t>(brightAt.x), static_cast<uint32_t>(brightAt.y), bright);
            ExpectPixel(image, static_cast<uint32_t>(dimAt.x), static_cast<uint32_t>(dimAt.y), dim);
            // The corners the other way round: where a flipped row would have the quads
            ExpectPixel(image, static_cast<uint32_t>(brightAt.x), kHeight - 1 - static_cast<uint32_t>(brightAt.y), background);
            ExpectPixel(image, kWidth - 1 - static_cast<uint32_t>(dimAt.x), static_cast<uint32_t>(dimAt.y), background);
            ExpectPixel(image, kWidth - 2, 2, background);
        }

        /// The 2D rect keeps its colour over the picture, over the quad and beside it
        static void ExpectTheRectUntouched(const PixelBuffer& image) {
            ExpectPixel(image, static_cast<uint32_t>(kRectX) + 2, static_cast<uint32_t>(kRectY) + 2, kRectColor);
            ExpectPixel(image, static_cast<uint32_t>(kRectX + kRectWidth) - 2, static_cast<uint32_t>(kRectY + kRectHeight) - 2, kRectColor);
        }

        Scene3D scene;
        IntrusivePtr<Mesh> quad;
        Renderer3D renderer3D;
    };

    /// With no tonemap the sun's colour clips; ACES brings it below 255 by its own curve, at the scene's exposure too; the 2D rect is no
    /// part of what is tonemapped, and the clear colour reaches the HDR target, so the background is tonemapped with the rest
    inline void ExpectAcesToTonemapTheLitPictureAndSpareTheTwoD(IRenderer& backend) {
        IGpuDevice* gpu = backend.GetGpuDevice();
        ASSERT_NE(gpu, nullptr);
        ASSERT_TRUE(gpu->SupportsColorFormat(ColorFormat::Rgba16Float));
        ChainScene chain(backend);
        const Vec4 clear = ColorToLinear(kBackground);
        const Vec3 clearLinear{clear.x, clear.y, clear.z};

        const PixelBuffer straight = chain.Capture(backend, Tonemap::None, 1.0f);
        chain.ExpectFacesAndBackground(straight, Encoded(Lit(kBrightTint, kBrightCenter)), Encoded(Lit(kDimTint, kDimCenter)), kBackground);
        const Vec2 brightAt = chain.PixelOf(kBrightCenter);
        const size_t offset = (static_cast<size_t>(brightAt.y) * straight.width + static_cast<size_t>(brightAt.x)) * kPixelChannels;
        ASSERT_LT(offset, straight.rgba.size());
        EXPECT_EQ(straight.rgba[offset], 255) << "the sun's red is clipped without a tonemap";
        ChainScene::ExpectTheRectUntouched(straight);

        for (const float exposure : {1.0f, 0.5f}) {
            SCOPED_TRACE(::testing::Message() << "exposure " << exposure);
            const PixelBuffer image = chain.Capture(backend, Tonemap::Aces, exposure);
            const Color bright = Encoded(AcesFit(Lit(kBrightTint, kBrightCenter) * exposure));
            EXPECT_LT(bright.r, 255);
            chain.ExpectFacesAndBackground(image, bright, Encoded(AcesFit(Lit(kDimTint, kDimCenter) * exposure)), Encoded(AcesFit(clearLinear * exposure)));
            ChainScene::ExpectTheRectUntouched(image);
        }
    }

    /// AgX keeps the highlight below 255 and the order of the faces; the picture is the one of the case above, so a row flipped by the chain
    /// shows. The fit's outset matrix lifts red above 1 at the top of its range (a sun of 4 on this tint), so the case looks at half the exposure
    inline void ExpectAgxToKeepTheHighlightBelowWhiteAndTheOrderOfTheFaces(IRenderer& backend) {
        IGpuDevice* gpu = backend.GetGpuDevice();
        ASSERT_NE(gpu, nullptr);
        ASSERT_TRUE(gpu->SupportsColorFormat(ColorFormat::Rgba16Float));
        ChainScene chain(backend);
        const PixelBuffer image = chain.Capture(backend, Tonemap::Agx, 0.5f);

        const auto channels = [&](const Vec2& at) {
            const size_t offset = (static_cast<size_t>(at.y) * image.width + static_cast<size_t>(at.x)) * kPixelChannels;
            return offset + kPixelChannels <= image.rgba.size() ? Array<int, 3>{image.rgba[offset], image.rgba[offset + 1], image.rgba[offset + 2]} : Array<int, 3>{};
        };
        const Array<int, 3> bright = channels(chain.PixelOf(kBrightCenter));
        const Array<int, 3> dim = channels(chain.PixelOf(kDimCenter));
        EXPECT_LT(*std::max_element(bright.begin(), bright.end()), 255);
        EXPECT_GT(bright[0], dim[0]);
        EXPECT_GT(dim[0], 0);
        // The background is the clear colour through the curve: neither black nor the clear colour itself
        const Array<int, 3> corner = channels(Vec2{static_cast<float>(kWidth - 2), 2.0f});
        EXPECT_GT(corner[2], 0);
        EXPECT_NE(corner[2], static_cast<int>(kBackground.b));
        ChainScene::ExpectTheRectUntouched(image);
    }

}  // namespace BECore::Tests::GpuHdr
