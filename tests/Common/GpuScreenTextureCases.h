#pragma once

// A shader of every numbered texture slot and a BAGI_SCREEN_TEXTURE, drawn by a GPU backend: each case takes a started backend with a back
// buffer of GpuPass::kWidth x kHeight

#include <BECore/Renderer/IRenderTarget.h>
#include <Common/GpuGameShaderCases.h>

namespace BECore::Tests::GpuScreenTexture {

    inline constexpr StringView kDescriptor = R"(<Shader source="ScreenSlot.slang" vertexEntry="vsMain" fragmentEntry="fsMain"/>)";
    inline constexpr StringView kTintedDescriptor = R"(<Shader source="ScreenSlot.slang" vertexEntry="vsMain" fragmentEntry="fsMain"><defines><item value="TINTED"/></defines></Shader>)";
    inline constexpr StringView kBareDescriptor = R"(<Shader source="ScreenSlot.slang" vertexEntry="vsMain" fragmentEntry="fsMain"><defines><item value="BARE"/></defines></Shader>)";

    // Shows the screen texture plus the seven numbered ones, so a case sees which of them arrived. TINTED multiplies the screen texture by the
    // first element of the frame storage. BARE has the screen texture alone: no Frame block, no numbered slot
    inline constexpr StringView kSource = R"(#include "ShaderBindings.slangh"

#ifndef BARE
struct FrameConstants {
    float4 scale;
};

BAGI_FRAME_BLOCK ConstantBuffer<FrameConstants> frame;
#endif
#ifdef TINTED
BAGI_STORAGE_BUFFER StructuredBuffer<float4> tints;
#endif
#ifndef BARE
BAGI_TEXTURE(0) Sampler2D map0;
BAGI_TEXTURE(1) Sampler2D map1;
BAGI_TEXTURE(2) Sampler2D map2;
BAGI_TEXTURE(3) Sampler2D map3;
BAGI_TEXTURE(4) Sampler2D map4;
BAGI_TEXTURE(5) Sampler2D map5;
BAGI_TEXTURE(6) Sampler2D map6;
BAGI_SCREEN_TEXTURE(7) Sampler2D screenMap;
#else
BAGI_SCREEN_TEXTURE(0) Sampler2D screenMap;
#endif

struct VertexOutput {
    float4 position : SV_Position;
    float4 tint;
};

[shader("vertex")]
VertexOutput vsMain([[vk::location(0)]] float2 position : POSITION) {
    VertexOutput output;
    output.tint = float4(1.0, 1.0, 1.0, 1.0);
#ifdef TINTED
    output.tint = tints[0];
#endif
#ifndef BARE
    output.position = float4(position * frame.scale.x, 0.0, 1.0);
#else
    output.position = float4(position, 0.0, 1.0);
#endif
    return output;
}

[shader("fragment")]
float4 fsMain(VertexOutput input) : SV_Target {
    const float2 middle = float2(0.5, 0.5);
    float3 color = screenMap.Sample(middle).rgb * input.tint.rgb;
#ifndef BARE
    color += map0.Sample(middle).rgb + map1.Sample(middle).rgb + map2.Sample(middle).rgb + map3.Sample(middle).rgb;
    color += map4.Sample(middle).rgb + map5.Sample(middle).rgb + map6.Sample(middle).rgb;
#endif
    return float4(color, 1.0);
}
)";

    inline constexpr uint32_t kNumberedSlots = 7;
    inline constexpr uint32_t kScreenSlot = kNumberedSlots;
    inline constexpr uint32_t kTintStride = sizeof(Vec4);
    inline constexpr Array<uint32_t, 6> kQuadIndices{0, 1, 2, 0, 2, 3};

    /// The layer with the three shaders, and the textures of the numbered slots: black but for the last, which adds blue
    struct Fixture {
        explicit Fixture(IRenderer& backend) : layer("ScreenSlot", kDescriptor, kSource), device(backend.GetGpuDevice()) {
            layer.WriteShaderFile("ScreenSlotTinted.shader", kTintedDescriptor);
            layer.WriteShaderFile("ScreenSlotBare.shader", kBareDescriptor);
            CoreManager::GetShaderLibrary().Refresh();
            black = Solid(backend, Color{0, 0, 0, 255});
            blue = Solid(backend, Color{0, 0, kBlue, 255});
        }

        static IntrusivePtr<ITexture> Solid(IRenderer& backend, const Color& color) {
            const Array<uint8_t, kPixelChannels> pixel{color.r, color.g, color.b, color.a};
            return backend.CreateTexture(pixel.data(), 1, 1);
        }

        [[nodiscard]] IntrusivePtr<IGpuPipeline> Pipeline(ShaderId shader, uint32_t frameSize, uint32_t storageStride = 0) const {
            PipelineDesc desc = GpuGameShader::MakeGameSolidPipelineDesc(shader);
            desc.frameConstantsSize = frameSize;
            desc.storageStride = storageStride;
            std::expected<IntrusivePtr<IGpuPipeline>, String> made = device->CreatePipeline(desc);
            EXPECT_TRUE(made.has_value()) << made.error().c_str();
            return made ? std::move(*made) : IntrusivePtr<IGpuPipeline>{};
        }

        /// The pipeline with its Frame block and numbered textures, inside a pass; the screen slot is the caller's
        void Bind(IGpuPipeline& pipeline) const {
            device->SetPipeline(pipeline);
            const Vec4 scale{1.0f, 1.0f, 1.0f, 1.0f};
            device->SetConstants(ConstantsSlot::Frame, BytesOf(scale));
            for (uint32_t slot = 0; slot + 1 < kNumberedSlots; ++slot) {
                device->SetTexture(slot, *black);
            }
            device->SetTexture(kNumberedSlots - 1, *blue);
        }

        /// A quad from @p left to @p right over the whole height, in clip space
        void Draw(float left, float right) const {
            const Array<float, 8> vertices{left, -1.0f, right, -1.0f, right, 1.0f, left, 1.0f};
            device->SetFrameGeometry({reinterpret_cast<const std::byte*>(vertices.data()), sizeof(vertices)}, kQuadIndices);
            device->DrawIndexed(static_cast<uint32_t>(kQuadIndices.size()), 0, 0);
        }

        static constexpr uint8_t kBlue = 200;

        GpuGameShader::GameShaderLayer layer;
        IGpuDevice* device = nullptr;
        IntrusivePtr<ITexture> black;
        IntrusivePtr<ITexture> blue;
    };

    inline constexpr uint32_t kLeftX = GpuPass::kWidth / 4;
    inline constexpr uint32_t kRightX = 3 * GpuPass::kWidth / 4;
    inline constexpr uint32_t kMiddleY = GpuPass::kHeight / 2;

    /// The pipeline of all eight slots is made and shows the screen texture beside the numbered ones; another texture in the screen slot between
    /// two draws of a pass shows at once
    inline void ExpectTheScreenTextureToDrawBesideSevenNumbered(IRenderer& backend) {
        const Fixture f(backend);
        ASSERT_TRUE(f.layer.mounted);
        const IntrusivePtr<IGpuPipeline> pipeline = f.Pipeline("ScreenSlot"_intern, sizeof(Vec4));
        ASSERT_TRUE(pipeline);
        const IntrusivePtr<ITexture> red = Fixture::Solid(backend, Color{220, 0, 0, 255});
        const IntrusivePtr<ITexture> green = Fixture::Solid(backend, Color{0, 160, 0, 255});

        PassDesc pass;
        pass.colorLoadOp = PassLoadOp::Load;
        const PixelBuffer image = CaptureFrame(backend, GpuPass::kBackground, [&] {
            f.device->BeginPass(pass);
            f.Bind(*pipeline);
            f.device->SetTexture(kScreenSlot, *red);
            f.Draw(-1.0f, 0.0f);
            f.device->SetTexture(kScreenSlot, *green);
            f.Draw(0.0f, 1.0f);
            f.device->EndPass();
        });
        ExpectPixel(image, kLeftX, kMiddleY, Color{220, 0, Fixture::kBlue, 255});
        ExpectPixel(image, kRightX, kMiddleY, Color{0, 160, Fixture::kBlue, 255});
    }

    /// A render target in the screen slot, replaced by one of another size from frame to frame as a resize does: every frame shows its own,
    /// also when the new one gets the handles of a released one
    inline void ExpectAResizedScreenTargetToShow(IRenderer& backend) {
        const Fixture f(backend);
        ASSERT_TRUE(f.layer.mounted);
        const IntrusivePtr<IGpuPipeline> pipeline = f.Pipeline("ScreenSlot"_intern, sizeof(Vec4));
        ASSERT_TRUE(pipeline);
        // More frames than are in flight, so every frame slot comes round
        constexpr uint32_t kFrames = 6;
        constexpr uint32_t kFirstSide = 8;
        for (uint32_t i = 0; i < kFrames; ++i) {
            SCOPED_TRACE(::testing::Message() << "frame " << i);
            const Color color{static_cast<uint8_t>(40 * i + 30), static_cast<uint8_t>(220 - 30 * i), 0, 255};
            const IntrusivePtr<IRenderTarget> target = backend.CreateRenderTarget(kFirstSide + i, kFirstSide + i);
            ASSERT_TRUE(target);
            PassDesc fill;
            fill.target = target.Get();
            fill.clearColor = color;
            PassDesc pass;
            pass.colorLoadOp = PassLoadOp::Load;
            const PixelBuffer image = CaptureFrame(backend, GpuPass::kBackground, [&] {
                f.device->BeginPass(fill);
                f.device->EndPass();
                f.device->BeginPass(pass);
                f.Bind(*pipeline);
                f.device->SetTargetTexture(kScreenSlot, *target);
                f.Draw(-1.0f, 1.0f);
                f.device->EndPass();
            });
            ExpectPixel(image, GpuPass::kWidth / 2, kMiddleY, Color{color.r, color.g, Fixture::kBlue, 255});
        }
    }

    /// A depth texture in the screen slot, read in its red channel
    inline void ExpectADepthTextureInTheScreenSlotToBeRead(IRenderer& backend) {
        const Fixture f(backend);
        ASSERT_TRUE(f.layer.mounted);
        const IntrusivePtr<IGpuPipeline> pipeline = f.Pipeline("ScreenSlot"_intern, sizeof(Vec4));
        ASSERT_TRUE(pipeline);
        const DepthPainter painter(*f.device);
        const IntrusivePtr<IGpuDepthTexture> depth = f.device->CreateDepthTexture(GpuPass::kWidth, GpuPass::kHeight);
        ASSERT_TRUE(depth);
        constexpr float kDepth = 0.25f;
        const IntrusivePtr<Mesh> cover = Mesh::Create(*f.device, QuadData(-1.0f, -1.0f, 1.0f, 1.0f, kDepth));

        PassDesc pass;
        pass.colorLoadOp = PassLoadOp::Load;
        const PixelBuffer image = CaptureFrame(backend, GpuPass::kBackground, [&] {
            painter.Paint(*depth, *cover);
            f.device->BeginPass(pass);
            f.Bind(*pipeline);
            f.device->SetDepthTexture(kScreenSlot, *depth);
            f.Draw(-1.0f, 1.0f);
            f.device->EndPass();
        });
        ASSERT_FALSE(image.rgba.empty());
        const size_t middle = (static_cast<size_t>(kMiddleY) * image.width + GpuPass::kWidth / 2) * kPixelChannels;
        // The red channel alone: what the other channels of a depth sample hold differs by backend
        EXPECT_NEAR(static_cast<int>(image.rgba[middle]), static_cast<int>(LinearToSrgb(kDepth)), kPixelTolerance);
    }

    /// The screen texture with frame storage beside it in one pipeline, and with nothing beside it
    inline void ExpectTheScreenTextureBesideStorageAndAlone(IRenderer& backend) {
        const Fixture f(backend);
        ASSERT_TRUE(f.layer.mounted);
        const IntrusivePtr<IGpuPipeline> tinted = f.Pipeline("ScreenSlotTinted"_intern, sizeof(Vec4), kTintStride);
        const IntrusivePtr<IGpuPipeline> bare = f.Pipeline("ScreenSlotBare"_intern, 0);
        ASSERT_TRUE(tinted && bare);
        const IntrusivePtr<ITexture> yellow = Fixture::Solid(backend, Color{220, 160, 0, 255});

        PassDesc pass;
        pass.colorLoadOp = PassLoadOp::Load;
        const PixelBuffer image = CaptureFrame(backend, GpuPass::kBackground, [&] {
            const Vec4 keepRed{1.0f, 0.0f, 0.0f, 1.0f};
            const GpuFrameStorage storage = f.device->AddFrameStorage(BytesOf(keepRed), kTintStride);
            f.device->BeginPass(pass);
            f.Bind(*tinted);
            f.device->SetFrameStorage(storage);
            f.device->SetTexture(kScreenSlot, *yellow);
            f.Draw(-1.0f, 0.0f);
            f.device->SetPipeline(*bare);
            f.device->SetTexture(0, *yellow);
            f.Draw(0.0f, 1.0f);
            f.device->EndPass();
        });
        ExpectPixel(image, kLeftX, kMiddleY, Color{220, 0, Fixture::kBlue, 255});
        ExpectPixel(image, kRightX, kMiddleY, Color{220, 160, 0, 255});
    }

}  // namespace BECore::Tests::GpuScreenTexture
