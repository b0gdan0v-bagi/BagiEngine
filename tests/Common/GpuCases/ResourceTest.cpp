#include <BECore/Renderer/MipChain.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Render3D/Vertex3D.h>
#include <Common/GpuCases/GpuTestBackend.h>
#include <Common/GpuPassCases.h>
#include <Common/GpuSingleDraw.h>
#include <CoreSDL/SDLScreenshot.h>

// The buffers, textures, targets and pipelines every GPU backend must make or refuse alike

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kSide = 32;
        constexpr uint32_t kDepthWidth = 24;
        constexpr uint32_t kDepthHeight = 16;
        constexpr uint32_t kTextureWidth = 8;
        constexpr uint32_t kTextureHeight = 4;
        constexpr uint32_t kBeyondAnyDevice = 1u << 30;
        const Color kBackground{10, 20, 30, 255};
        const Color kRed{255, 0, 0, 255};
        const Color kGreen{0, 200, 40, 255};
        const Color kBlack{0, 0, 0, 255};

        PixelBuffer SolidImage(uint32_t width, uint32_t height, const Color& colour) {
            PixelBuffer image;
            image.width = width;
            image.height = height;
            for (uint32_t pixel = 0; pixel < width * height; ++pixel) {
                image.rgba.insert(image.rgba.end(), {colour.r, colour.g, colour.b, colour.a});
            }
            return image;
        }

        void ForEachDevice(FunctionRef<void(IGpuDevice& device)> body) {
            GpuBackend::ForEach(kSide, kSide, [&body](IRenderer& renderer) {
                IGpuDevice* device = renderer.GetGpuDevice();
                ASSERT_NE(device, nullptr) << renderer.GetNoGpuDeviceReason().c_str();
                body(*device);
            });
        }

        IntrusivePtr<IGpuBuffer> MakeBuffer(IGpuDevice& device, BufferUsage usage, uint32_t size, Span<const std::byte> initial) {
            BufferDesc desc;
            desc.usage = usage;
            desc.size = size;
            return device.CreateBuffer(desc, initial);
        }

        void ExpectPipeline(IGpuDevice& device, const PipelineDesc& desc) {
            SCOPED_TRACE(desc.shader.CStr());
            const std::expected<IntrusivePtr<IGpuPipeline>, String> made = device.CreatePipeline(desc);
            EXPECT_TRUE(made.has_value()) << made.error().c_str();
        }

        void ExpectRefusal(IGpuDevice& device, const PipelineDesc& desc, StringView reason) {
            const std::expected<IntrusivePtr<IGpuPipeline>, String> made = device.CreatePipeline(desc);
            ASSERT_FALSE(made.has_value()) << "expected a refusal that says: " << reason.data();
            EXPECT_NE(made.error().find(reason.data()), String::npos) << made.error().c_str();
        }

    }  // namespace

    // Metal's validation layer ends the process on a copy whose size it does not take
    TEST(BE_GPU_SUITE(ResourceTest), VertexAndIndexBuffersOfAnySizeAreMade) {
        ForEachDevice([](IGpuDevice& device) {
            const Array<Vertex3D, 3> vertices{};
            const Array<uint16_t, 3> shortIndices{0, 1, 2};
            const Array<uint32_t, 3> longIndices{0, 1, 2};
            const auto bytes = [](const auto& values) { return Span<const std::byte>{reinterpret_cast<const std::byte*>(values.data()), sizeof(values)}; };

            const IntrusivePtr<IGpuBuffer> vertex = MakeBuffer(device, BufferUsage::Vertex, sizeof(vertices), bytes(vertices));
            const IntrusivePtr<IGpuBuffer> shorts = MakeBuffer(device, BufferUsage::Index, sizeof(shortIndices), bytes(shortIndices));
            const IntrusivePtr<IGpuBuffer> longs = MakeBuffer(device, BufferUsage::Index, sizeof(longIndices), bytes(longIndices));
            // Room to spare behind the initial data, and no initial data at all
            const IntrusivePtr<IGpuBuffer> roomy = MakeBuffer(device, BufferUsage::Index, 7 * sizeof(shortIndices), bytes(shortIndices));
            const IntrusivePtr<IGpuBuffer> blank = MakeBuffer(device, BufferUsage::Vertex, sizeof(vertices), {});

            ASSERT_TRUE(vertex && shorts && longs && roomy && blank);
            EXPECT_EQ(shorts->GetDesc().size, sizeof(shortIndices));
            EXPECT_EQ(longs->GetDesc().size, sizeof(longIndices));
            EXPECT_EQ(roomy->GetDesc().size, 7 * sizeof(shortIndices));
            EXPECT_EQ(roomy->GetDesc().usage, BufferUsage::Index);

            const Array<std::byte, 8> data{};
            EXPECT_FALSE(MakeBuffer(device, BufferUsage::Vertex, 0, {}));
            EXPECT_FALSE(MakeBuffer(device, BufferUsage::Vertex, 4, {data.data(), data.size()}));
        });
    }

    // The validation layers tell of a buffer destroyed under the frame, where the picture happens to stay right
    TEST(BE_GPU_SUITE(ResourceTest), BuffersReleasedRightAfterTheDrawThatReadsThemAreDrawn) {
        GpuBackend::ForEach(kSide, kSide, [](IRenderer& renderer) {
            const GpuPass::Painter painter(renderer, false);
            ASSERT_TRUE(painter.pipeline);
            // The device then has the only references left, for the frame that is not submitted yet
            const auto paintAndRelease = [&painter](float left, float right, const Color& color) {
                const IntrusivePtr<Mesh> quad = painter.Quad(left, -1.0f, right, 1.0f);
                ASSERT_TRUE(quad);
                painter.Paint(GpuPass::LoadingPass(nullptr), *quad, color);
            };
            const PixelBuffer first = CaptureFrame(renderer, kBackground, [&] {
                paintAndRelease(-1.0f, -0.25f, kRed);
                // Of the same sizes, so it would take the storage of the first
                paintAndRelease(0.25f, 1.0f, kGreen);
            });
            ExpectPixel(first, kSide / 8, kSide / 2, kRed);
            ExpectPixel(first, kSide / 2, kSide / 2, kBackground);
            ExpectPixel(first, kSide * 7 / 8, kSide / 2, kGreen);

            const PixelBuffer second = CaptureFrame(renderer, kBackground, [&] { paintAndRelease(-1.0f, -0.25f, kGreen); });
            ExpectPixel(second, kSide / 8, kSide / 2, kGreen);
            ExpectPixel(second, kSide * 7 / 8, kSide / 2, kBackground);
        });
    }

    // SDL would end the process on a size the device cannot make, so the backend must not ask for it
    TEST(BE_GPU_SUITE(ResourceTest), ADepthTextureHasTheSizeAskedForAndAnImpossibleSizeIsEmpty) {
        ForEachDevice([](IGpuDevice& device) {
            const IntrusivePtr<IGpuDepthTexture> depth = device.CreateDepthTexture(kDepthWidth, kDepthHeight);
            ASSERT_TRUE(depth);
            EXPECT_EQ(depth->GetWidth(), kDepthWidth);
            EXPECT_EQ(depth->GetHeight(), kDepthHeight);
            EXPECT_EQ(depth->GetFormat(), DepthFormat::Depth32Float);
            EXPECT_FALSE(device.CreateDepthTexture(0, kDepthHeight));
            EXPECT_FALSE(device.CreateDepthTexture(kDepthWidth, 0));
            EXPECT_FALSE(device.CreateDepthTexture(kBeyondAnyDevice, kDepthHeight));
        });
    }

    // SDL's debug mode ends the process on a pipeline the driver does not take
    TEST(BE_GPU_SUITE(ResourceTest), PipelinesOfEveryBlendCullAndDepthStateAreMade) {
        ForEachDevice([](IGpuDevice& device) {
            for (const BlendMode blend : {BlendMode::Alpha, BlendMode::Add, BlendMode::Multiply}) {
                PipelineDesc desc = GpuSingleDraw::MakeSingleLitPipelineDesc();
                desc.blend = blend;
                ExpectPipeline(device, desc);
            }

            PipelineDesc flat = GpuSingleDraw::MakeSingleLitPipelineDesc();
            flat.depthTest = false;
            flat.depthWrite = false;
            flat.depthFormat = DepthFormat::None;
            flat.cullMode = CullMode::None;
            ExpectPipeline(device, flat);

            PipelineDesc writeOnly = GpuSingleDraw::MakeSingleLitPipelineDesc();
            writeOnly.depthTest = false;
            writeOnly.cullMode = CullMode::Front;
            ExpectPipeline(device, writeOnly);

            ExpectPipeline(device, GpuSingleDraw::MakeSingleShadowedLitPipelineDesc());

            ExpectPipeline(device, GpuSingleDraw::MakeSingleShadowDepthPipelineDesc());
            PipelineDesc untested = GpuSingleDraw::MakeSingleShadowDepthPipelineDesc();
            untested.depthTest = false;
            untested.cullMode = CullMode::None;
            ExpectPipeline(device, untested);
        });
    }

    TEST(BE_GPU_SUITE(ResourceTest), PipelinesWithAnInstanceLayoutAreMade) {
        ForEachDevice([](IGpuDevice& device) {
            // Attributes the shader does not read
            PipelineDesc unread = GpuSingleDraw::MakeSingleLitPipelineDesc();
            unread.instanceLayout.stride = 2 * VertexFormatSize(VertexFormat::Float4);
            unread.instanceLayout.AddAttribute(kVertex3DUvLocation + 1, VertexFormat::Float4, 0);
            unread.instanceLayout.AddAttribute(kVertex3DUvLocation + 2, VertexFormat::Float4, VertexFormatSize(VertexFormat::Float4));
            ExpectPipeline(device, unread);

            // An input the shader reads, taken once per instance
            PipelineDesc read = GpuSingleDraw::MakeSingleLitPipelineDesc();
            read.vertexLayout = {};
            read.vertexLayout.stride = sizeof(Vertex3D);
            read.vertexLayout.AddAttribute(kVertex3DPositionLocation, VertexFormat::Float3, offsetof(Vertex3D, position));
            read.vertexLayout.AddAttribute(kVertex3DNormalLocation, VertexFormat::Float3, offsetof(Vertex3D, normal));
            read.instanceLayout.stride = VertexFormatSize(VertexFormat::Float2);
            read.instanceLayout.AddAttribute(kVertex3DUvLocation, VertexFormat::Float2, 0);
            ExpectPipeline(device, read);

            ExpectPipeline(device, Renderer3D::MakeInstancedLitPipelineDesc());
            ExpectPipeline(device, Renderer3D::MakeInstancedShadowedLitPipelineDesc());
            ExpectPipeline(device, Renderer3D::MakeInstancedShadowDepthPipelineDesc());
            ExpectPipeline(device, Renderer3D::MakeInstancedWindShadowDepthPipelineDesc());
        });
    }

    TEST(BE_GPU_SUITE(ResourceTest), ARefusedPipelineSaysWhy) {
        ForEachDevice([](IGpuDevice& device) {
            PipelineDesc frame = GpuSingleDraw::MakeSingleLitPipelineDesc();
            frame.frameConstantsSize -= kConstantsAlignment;
            ExpectRefusal(device, frame, "the shader declares");

            PipelineDesc draw = GpuSingleDraw::MakeSingleLitPipelineDesc();
            draw.drawConstantsSize = 0;
            ExpectRefusal(device, draw, "the shader declares");

            PipelineDesc noNormal = GpuSingleDraw::MakeSingleLitPipelineDesc();
            noNormal.vertexLayout = {};
            noNormal.vertexLayout.stride = sizeof(Vertex3D);
            noNormal.vertexLayout.AddAttribute(kVertex3DPositionLocation, VertexFormat::Float3, offsetof(Vertex3D, position));
            noNormal.vertexLayout.AddAttribute(kVertex3DUvLocation, VertexFormat::Float2, offsetof(Vertex3D, uv));
            ExpectRefusal(device, noNormal, "reads location 1");

            PipelineDesc withColor = GpuSingleDraw::MakeSingleShadowDepthPipelineDesc();
            withColor.colorAttachment = true;
            ExpectRefusal(device, withColor, "no fragment stage");

            // A rule every backend applies (ValidatePipelineDesc)
            PipelineDesc noDepthFormat = GpuSingleDraw::MakeSingleLitPipelineDesc();
            noDepthFormat.depthFormat = DepthFormat::None;
            ExpectRefusal(device, noDepthFormat, "no depth format");
        });
    }

    TEST(BE_GPU_SUITE(ResourceTest), ATextureGetsItsMipLevelsAndCountsThem) {
        GpuBackend::ForEach(kSide, kSide, [](IRenderer& renderer) {
            constexpr uint32_t kWidth = 6;
            constexpr uint32_t kHeight = 4;
            const Array<uint8_t, kWidth * kHeight * kPixelChannels> pixels{};
            const uint64_t chainBytes = MipChain::ChainBytes(kWidth, kHeight, 3);
            renderer.TakeRenderCounters();
            const IntrusivePtr<ITexture> full = renderer.CreateTexture(pixels.data(), kWidth, kHeight);
            ASSERT_TRUE(full);
            EXPECT_EQ(full->GetMipLevelCount(), 3u);
            EXPECT_EQ(full->GetMemoryUsage(), chainBytes);
            EXPECT_EQ(renderer.TakeRenderCounters().textureUploadBytes, chainBytes);

            const IntrusivePtr<ITexture> flat = renderer.CreateTexture(pixels.data(), kWidth, kHeight, TextureMips::None());
            ASSERT_TRUE(flat);
            EXPECT_EQ(flat->GetMipLevelCount(), 1u);
            EXPECT_EQ(flat->GetMemoryUsage(), pixels.size());
            EXPECT_EQ(renderer.TakeRenderCounters().textureUploadBytes, pixels.size());

            EXPECT_FALSE(renderer.CreateTexture(pixels.data(), 0, kHeight));
            EXPECT_FALSE(renderer.CreateTexture(nullptr, kWidth, kHeight));
            EXPECT_FALSE(renderer.CreateTexture(pixels.data(), kBeyondAnyDevice, 1));
            EXPECT_EQ(renderer.TakeRenderCounters().textureUploadBytes, 0u);
        });
    }

    // The files of a model keep their pictures as PNG or JPEG in memory, which the renderer decodes
    TEST(BE_GPU_SUITE(ResourceTest), APictureInMemoryIsDecoded) {
        GpuBackend::ForEach(kSide, kSide, [](IRenderer& renderer) {
            const std::expected<PngImage, String> png = EncodePng(SolidImage(kTextureWidth, kTextureHeight, kRed), 0);
            ASSERT_TRUE(png) << png.error().c_str();
            const std::expected<PixelBuffer, String> decoded = renderer.DecodeImage({png->bytes.data(), png->bytes.size()}, kSide);
            ASSERT_TRUE(decoded) << decoded.error().c_str();
            EXPECT_EQ(decoded->width, kTextureWidth);
            EXPECT_EQ(decoded->height, kTextureHeight);
            ExpectPixel(*decoded, 0, 0, kRed);
        });
    }

    TEST(BE_GPU_SUITE(ResourceTest), ABoundTargetIsTheOutputAndStartsWithTheColourOfClear) {
        GpuBackend::ForEach(kSide, kSide, [](IRenderer& renderer) {
            const IntrusivePtr<IRenderTarget> target = renderer.CreateRenderTarget(kTextureWidth, kTextureHeight);
            ASSERT_TRUE(target);
            EXPECT_EQ(target->GetWidth(), kTextureWidth);
            EXPECT_EQ(target->GetHeight(), kTextureHeight);
            if (GpuBackend::ShowsOffscreenTargetsToImGui()) {
                EXPECT_NE(target->GetImGuiTextureId(), nullptr);
            }

            CaptureFrame(renderer, kBackground, [] {});
            // Between frames nothing is bound
            renderer.SetRenderTarget(target.Get());
            EXPECT_EQ(renderer.GetOutputWidth(), static_cast<float>(kSide));

            const PixelBuffer back = CaptureFrame(renderer, kBackground, [&] {
                renderer.Clear(kGreen);
                renderer.SetRenderTarget(target.Get());
                EXPECT_EQ(renderer.GetOutputWidth(), static_cast<float>(kTextureWidth));
                EXPECT_EQ(renderer.GetOutputHeight(), static_cast<float>(kTextureHeight));
                renderer.UnsetRenderTarget();
                EXPECT_EQ(renderer.GetOutputWidth(), static_cast<float>(kSide));
            });
            ExpectPixel(back, kSide / 2, kSide / 2, kBackground);
            ExpectPixel(GpuBackend::ReadTarget(renderer, *target), kTextureWidth - 1, kTextureHeight - 1, kGreen);

            // The colour of a Clear() serves one binding, and a target left bound is unbound at the present
            CaptureFrame(renderer, kBackground, [&] { renderer.SetRenderTarget(target.Get()); });
            EXPECT_EQ(renderer.GetOutputWidth(), static_cast<float>(kSide));
            ExpectPixel(GpuBackend::ReadTarget(renderer, *target), 0, 0, kBlack);

            EXPECT_FALSE(renderer.CreateRenderTarget(0, kTextureHeight));
            EXPECT_FALSE(renderer.CreateRenderTarget(kTextureWidth, kBeyondAnyDevice));
        });
    }

    // What the backend of the first start made is neither drawn nor drawn into by the second
    TEST(BE_GPU_SUITE(ResourceTest), WhatOutlivesDestroyIsHarmless) {
        GpuBackend::ForEachRestartable(kSide, kSide, [](IRenderer& renderer, FunctionRef<bool()> start) {
            const PixelBuffer pixels = SolidImage(kTextureWidth, kTextureHeight, kRed);
            const IntrusivePtr<ITexture> texture = renderer.CreateTexture(pixels.rgba.data(), kTextureWidth, kTextureHeight);
            const IntrusivePtr<IRenderTarget> target = renderer.CreateRenderTarget(kSide, kSide);
            ASSERT_TRUE(texture && target);

            renderer.BeginFrame(kBackground);
            renderer.SetRenderTarget(target.Get());
            renderer.Destroy();
            EXPECT_EQ(texture->GetNativeHandle(), nullptr);
            EXPECT_EQ(target->GetImGuiTextureId(), nullptr);
            EXPECT_EQ(renderer.GetOutputWidth(), 0.0f);
            EXPECT_FALSE(renderer.CreateTexture(pixels.rgba.data(), kTextureWidth, kTextureHeight));
            EXPECT_FALSE(renderer.CreateRenderTarget(kSide, kSide));

            ASSERT_TRUE(start());
            Optional<CaptureResult> refused;
            renderer.RequestTargetCapture(target, [&refused](CaptureResult result) { refused = std::move(result); });
            ASSERT_TRUE(refused);
            EXPECT_FALSE(refused->has_value());
            const IntrusivePtr<ITexture> fresh = renderer.CreateTexture(pixels.rgba.data(), kTextureWidth, kTextureHeight);
            ASSERT_TRUE(fresh);
            renderer.TakeRenderCounters();
            const PixelBuffer image = CaptureFrame(renderer, kBackground, [&] {
                renderer.SetRenderTarget(target.Get());
                EXPECT_EQ(renderer.GetOutputWidth(), static_cast<float>(kSide));
                renderer.DrawTexture(*texture, nullptr, 0.0f, 0.0f, 4.0f, 4.0f);
                renderer.UnsetRenderTarget();
                renderer.DrawTexture(*fresh, nullptr, 8.0f, 8.0f, 4.0f, 4.0f);
            });
            EXPECT_EQ(renderer.TakeRenderCounters().drawCalls, 1u) << "the texture of the new start alone is drawn";
            ExpectPixel(image, 2, 2, kBackground);
            ExpectPixel(image, 10, 10, kRed);
        });
    }

}  // namespace BECore::Tests
