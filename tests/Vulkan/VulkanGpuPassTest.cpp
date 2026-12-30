#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/Render3D/Mesh.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <Common/GpuPassCases.h>
#include <Common/GpuSingleDraw.h>
#include <Common/LogRecorder.h>
#include <CoreVulkan/Gpu/VulkanGpuDevice.h>
#include <CoreVulkan/VulkanRenderTarget.h>
#include <CoreVulkan/VulkanRendererBackend.h>
#include <Vulkan/VulkanTestSupport.h>

namespace BECore::Tests {

    using namespace GpuPass;

    namespace {

        constexpr int kFrames = VulkanRendererBackend::kMaxFramesInFlight + 1;

        size_t FramebufferCount(VulkanRendererBackend& backend) {
            return static_cast<VulkanGpuDevice&>(*backend.GetGpuDevice()).GetResources().GetFramebuffers().GetCount();
        }

    }  // namespace

    TEST(VulkanGpuPassTest, ANewSizeBetweenFramesGetsANewDepthTextureWhileFramesAreInFlight) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) {
            IntrusivePtr<IRenderTarget> small = backend.CreateRenderTarget(kTargetWidth, kTargetHeight);
            IntrusivePtr<IRenderTarget> large = backend.CreateRenderTarget(kTargetWidth * 2, kTargetHeight * 2);
            ASSERT_TRUE(small && large && backend.GetGpuDevice());
            const TintedCube cube(*backend.GetGpuDevice(), kPurple);
            Renderer3D renderer3D;
            const auto drawInto = [&](IRenderTarget& target) {
                backend.Clear(kGreen);
                backend.SetRenderTarget(&target);
                cube.Render(backend, renderer3D);
                backend.UnsetRenderTarget();
            };
            // Nothing waits between these: the depth texture of a frame goes while the frame may be in flight
            for (int frame = 0; frame < kFrames * 2; ++frame) {
                backend.BeginFrame(kBackground);
                drawInto(frame % 2 == 0 ? *small : *large);
                backend.Present();
            }
            // The framebuffers of the replaced depth textures went with them
            EXPECT_EQ(FramebufferCount(backend), 1u);
            CaptureFrame(backend, kBackground, [&] {
                drawInto(*small);
                drawInto(*large);
                cube.Render(backend, renderer3D);
            });
            const PixelBuffer smallImage = ReadTarget(backend, *small);
            ExpectPixel(smallImage, kTargetWidth / 2, kTargetHeight / 2, cube.ShownAt(kTargetWidth, kTargetHeight, kTargetWidth / 2, kTargetHeight / 2));
            ExpectPixel(smallImage, 2, 2, kGreen);
            const PixelBuffer largeImage = ReadTarget(backend, *large);
            ExpectPixel(largeImage, kTargetWidth, kTargetHeight, cube.ShownAt(kTargetWidth * 2, kTargetHeight * 2, kTargetWidth, kTargetHeight));
            ExpectPixel(largeImage, 2, 2, kGreen);

            // And those of a target go with the target
            backend.BeginFrame(kBackground);
            drawInto(*small);
            backend.Present();
            const size_t before = FramebufferCount(backend);
            small = {};
            EXPECT_EQ(FramebufferCount(backend), before - 1);
            large = {};
            CaptureFrame(backend, kBackground, [&] { cube.Render(backend, renderer3D); });
        });
    }

    TEST(VulkanGpuPassTest, ASwitchOfPipelinesKeepsTheTexturesAndDrawsWithTheFrameBlockSetLast) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) {
            IGpuDevice& device = *backend.GetGpuDevice();
            // Two pipelines of one layout, and the lit one of Painter, whose layout is another
            const std::expected<IntrusivePtr<IGpuPipeline>, String> alpha = device.CreatePipeline(GpuPainter2D::MakePipelineDesc(BlendMode::Alpha));
            const std::expected<IntrusivePtr<IGpuPipeline>, String> add = device.CreatePipeline(GpuPainter2D::MakePipelineDesc(BlendMode::Add));
            const Painter other(backend, false);
            ASSERT_TRUE(alpha.has_value() && add.has_value() && other.pipeline);
            const Color black{0, 0, 0, 255};
            const Color red{255, 0, 0, 255};
            const Color white{255, 255, 255, 255};
            const Array<uint8_t, 4> redTexel{red.r, red.g, red.b, red.a};
            const IntrusivePtr<ITexture> texture = backend.CreateTexture(redTexel.data(), 1, 1);
            const IntrusivePtr<Mesh> bottomRight = other.Quad(0.0f, -1.0f, 1.0f, 0.0f);
            const Draw2DConstants whole = GpuPainter2D::MakeConstants(kWidth, kHeight, true);
            // Draws at half the x of the vertices
            const Draw2DConstants halved = GpuPainter2D::MakeConstants(kWidth * 2, kHeight, true);

            const auto use = [&device](IGpuPipeline& pipeline, const Draw2DConstants& constants) {
                device.SetPipeline(pipeline);
                device.SetConstants(ConstantsSlot::Frame, BytesOf(constants));
            };
            const auto draw = [&device, &white](float left, float top, float width) {
                constexpr float kHigh = 8.0f;
                const Array<GeometryVertex, 4> corners{GeometryVertex{left, top, white, 0.0f, 0.0f}, GeometryVertex{left + width, top, white, 1.0f, 0.0f},
                                                       GeometryVertex{left + width, top + kHigh, white, 1.0f, 1.0f}, GeometryVertex{left, top + kHigh, white, 0.0f, 1.0f}};
                const Array<uint32_t, kQuadIndexCount> indices{0, 1, 2, 0, 2, 3};
                device.SetFrameGeometry(BytesOf(corners), indices);
                device.DrawIndexed(kQuadIndexCount, 0, 0);
            };

            const PixelBuffer image = CaptureFrame(backend, black, [&] {
                device.BeginPass(LoadingPass(nullptr));
                use(**alpha, whole);
                device.SetTexture(0, *texture);
                draw(0.0f, 0.0f, 8.0f);
                // The same layout and bytes: nothing is bound again by the caller
                use(**add, whole);
                draw(8.0f, 0.0f, 8.0f);
                // The same layout, other bytes
                use(**alpha, halved);
                draw(40.0f, 0.0f, 16.0f);
                use(**add, halved);
                draw(64.0f, 0.0f, 16.0f);
                // And the first bytes again, which are not the ones set last
                use(**alpha, whole);
                draw(48.0f, 0.0f, 8.0f);
                // Another layout, which leaves its white texture in slot 0
                other.Draw(*bottomRight, kGreen);
                use(**alpha, whole);
                draw(0.0f, 16.0f, 8.0f);
                // A texture set before a switch is still to be bound after it
                device.SetTexture(0, *texture);
                use(**add, whole);
                draw(8.0f, 16.0f, 8.0f);
                device.EndPass();
            });

            ExpectPixel(image, 4, 4, red);
            ExpectPixel(image, 12, 4, red);
            ExpectPixel(image, 24, 4, red);
            ExpectPixel(image, 36, 4, red);
            ExpectPixel(image, 44, 4, black);
            ExpectPixel(image, 52, 4, red);
            ExpectPixel(image, kWidth * 3 / 4, kHeight * 3 / 4, kGreen);
            ExpectPixel(image, 4, 20, white);
            ExpectPixel(image, 12, 20, red);
        });
    }

    TEST(VulkanGpuPassTest, WhatOutlivesDestroyIsHarmlessAndTheBackendStartedAgainDraws3D) {
        ForEachAdapter([](uint32_t adapter) {
            const IntrusivePtr<VulkanRendererBackend> backend = New<VulkanRendererBackend>();
            EXPECT_EQ(backend->GetGpuDevice(), nullptr);
            ASSERT_TRUE(backend->InitializeOffscreen(kWidth, kHeight, adapter).has_value());
            const IntrusivePtr<IGpuDevice> old(backend->GetGpuDevice());
            ASSERT_TRUE(old);
            const TintedCube oldCube(*old, kPurple);
            const IntrusivePtr<IGpuDepthTexture> oldDepth = old->CreateDepthTexture(kWidth, kHeight);
            Renderer3D renderer3D;
            ExpectPixel(CaptureFrame(*backend, kBackground, [&] { oldCube.Render(*backend, renderer3D); }), kWidth / 2, kHeight / 2, oldCube.ShownAt(kWidth, kHeight, kWidth / 2, kHeight / 2));

            // Held past Destroy() and written before it, so the restarted backend would sample or load it but for its emptied handles
            IntrusivePtr<IRenderTarget> kept = backend->CreateRenderTarget(kTargetWidth, kTargetHeight);
            ASSERT_TRUE(kept);
            CaptureFrame(*backend, kBackground, [&] { backend->SetRenderTarget(kept.Get()); });

            // The last outside reference to a bound target goes in a frame that is never presented: Destroy() releases it
            {
                const IntrusivePtr<IRenderTarget> boundTarget = backend->CreateRenderTarget(kTargetWidth, kTargetHeight);
                backend->BeginFrame(kBackground);
                backend->SetRenderTarget(boundTarget.Get());
            }
            backend->Destroy();

            EXPECT_EQ(backend->GetGpuDevice(), nullptr);
            EXPECT_NE(backend->GetNoGpuDeviceReason().find("not started"), String::npos);
            EXPECT_FALSE(old->CreateBuffer({BufferUsage::Vertex, sizeof(Vertex3D), {}}, {}));
            EXPECT_FALSE(old->CreateDepthTexture(kWidth, kHeight));
            EXPECT_FALSE(old->CreatePipeline(GpuSingleDraw::MakeSingleLitPipelineDesc()).has_value());
            old->BeginPass(LoadingPass(oldDepth.Get()));
            old->SetVertexBuffer(oldCube.mesh->GetVertexBuffer());
            old->DrawIndexed(kQuadIndexCount, 0, 0);
            old->EndPass();

            ASSERT_TRUE(backend->InitializeOffscreen(kWidth, kHeight, adapter).has_value());
            ASSERT_NE(backend->GetGpuDevice(), nullptr);
            EXPECT_NE(backend->GetGpuDevice(), old.Get());

            // Null whatever value the new VkDevice has
            const VulkanRenderTarget& keptTarget = static_cast<const VulkanRenderTarget&>(*kept);
            EXPECT_TRUE(keptTarget.GetImage() == VK_NULL_HANDLE);
            EXPECT_TRUE(keptTarget.GetFramebuffer() == VK_NULL_HANDLE);
            const LogRecorder log;
            const PixelBuffer untouched = CaptureFrame(*backend, kBackground, [&] {
                backend->SetRenderTarget(kept.Get());
                EXPECT_EQ(backend->GetOutputWidth(), static_cast<float>(kWidth));
                IGpuDevice& device = *backend->GetGpuDevice();
                PassDesc pass = LoadingPass(nullptr);
                pass.target = kept.Get();
                pass.colorLoadOp = PassLoadOp::Clear;
                pass.clearColor = kGreen;
                device.BeginPass(pass);
                device.EndPass();
                device.BeginPass(LoadingPass(nullptr));
                device.SetTargetTexture(0, *kept);
                device.EndPass();
            });
            LogEvent::Flush();
            EXPECT_NE(log.Find(LogLevel::Error, {"the target of the pass is no render target of this backend"}), nullptr);
            EXPECT_NE(log.Find(LogLevel::Error, {"SetTargetTexture got no render target of this device"}), nullptr);
            ExpectPixel(untouched, kWidth / 2, kHeight / 2, kBackground);
            // Released while the backend runs again: nothing of it may reach the new device
            kept = {};

            {
                const TintedCube newCube(*backend->GetGpuDevice(), kOrange);
                // The mesh of the old device draws nothing on the new one
                const PixelBuffer stale = CaptureFrame(*backend, kBackground, [&] { oldCube.Render(*backend, renderer3D); });
                ExpectPixel(stale, kWidth / 2, kHeight / 2, kBackground);
                const PixelBuffer image = CaptureFrame(*backend, kBackground, [&] { newCube.Render(*backend, renderer3D); });
                ExpectPixel(image, kWidth / 2, kHeight / 2, newCube.ShownAt(kWidth, kHeight, kWidth / 2, kHeight / 2));
                renderer3D.Reset();
            }
            backend->Destroy();
        });
    }

}  // namespace BECore::Tests
