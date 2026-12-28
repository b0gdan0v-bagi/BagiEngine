#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/Render3D/Mesh.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <Common/GpuCaptureCases.h>
#include <Common/GpuPassCases.h>
#include <SdlGpu/SdlGpuTestSupport.h>

namespace BECore::Tests {

    using namespace GpuPass;

    namespace {

        constexpr uint32_t kFrames = SdlGpuRendererBackend::kMaxFramesInFlight + 1;
        constexpr uint32_t kBeyondAnyDevice = 1u << 30;

        const Color kBlack{0, 0, 0, 255};

        void ForEachTargetBackend(FunctionRef<void(SdlGpuRendererBackend&)> body) {
            ForEachSdlGpuBackend(kWidth, kHeight, [&body](SdlGpuRendererBackend& backend, SdlGpuDriver) { body(backend); });
        }

        void ExpectOutputSize(const IRenderer& renderer, uint32_t width, uint32_t height) {
            EXPECT_EQ(renderer.GetOutputWidth(), static_cast<float>(width));
            EXPECT_EQ(renderer.GetOutputHeight(), static_cast<float>(height));
        }

    }  // namespace

    TEST(SdlGpuTargetTest, ABoundTargetIsTheOutputAndStartsWithTheColourOfClear) {
        ForEachTargetBackend([](SdlGpuRendererBackend& backend) {
            const IntrusivePtr<IRenderTarget> target = backend.CreateRenderTarget(kTargetWidth, kTargetHeight);
            ASSERT_TRUE(target && backend.GetGpuDevice());
            EXPECT_EQ(target->GetWidth(), kTargetWidth);
            EXPECT_EQ(target->GetHeight(), kTargetHeight);
            const TintedCube cube(*backend.GetGpuDevice(), kPurple);
            Renderer3D renderer3D;

            for (uint32_t frame = 0; frame < kFrames; ++frame) {
                SCOPED_TRACE(::testing::Message() << "frame " << frame);
                const PixelBuffer back = CaptureFrame(backend, kBackground, [&] {
                    backend.Clear(kGreen);
                    backend.SetRenderTarget(target.Get());
                    ExpectOutputSize(backend, kTargetWidth, kTargetHeight);
                    cube.Render(backend, renderer3D);
                    backend.UnsetRenderTarget();
                    ExpectOutputSize(backend, kWidth, kHeight);
                });
                // Neither the clear colour of the target nor its pass reaches the back buffer
                ExpectPixel(back, 4, 4, kBackground);
                ExpectPixel(back, kWidth / 2, kHeight / 2, kBackground);
                const PixelBuffer drawn = ReadSdlGpuTarget(backend, *target);
                ExpectPixel(drawn, kTargetWidth / 2, kTargetHeight / 2, cube.ShownAt(kTargetWidth, kTargetHeight, kTargetWidth / 2, kTargetHeight / 2));
                ExpectPixel(drawn, 2, 2, kGreen);
            }

            // The colour of a Clear() serves one binding
            CaptureFrame(backend, kBackground, [&] {
                backend.SetRenderTarget(target.Get());
                backend.UnsetRenderTarget();
            });
            ExpectPixel(ReadSdlGpuTarget(backend, *target), kTargetWidth / 2, kTargetHeight / 2, kBlack);
        });
    }

    // What a floating ImGui window samples before a frame has drawn into the target
    TEST(SdlGpuTargetTest, ATargetNothingWroteIsOpaqueBlack) {
        ForEachTargetBackend([](SdlGpuRendererBackend& backend) {
            const IntrusivePtr<IRenderTarget> target = backend.CreateRenderTarget(kTargetWidth, kTargetHeight);
            ASSERT_TRUE(target);
            const PixelBuffer image = ReadSdlGpuTarget(backend, *target);
            ExpectPixel(image, 0, 0, kBlack);
            ExpectPixel(image, kTargetWidth - 1, kTargetHeight - 1, kBlack);
        });
    }

    TEST(SdlGpuTargetTest, AnExplicitTargetIsDrawnWithoutBeingBoundAndKeepsItsContent) {
        ForEachTargetBackend([](SdlGpuRendererBackend& backend) {
            ExpectAnExplicitTargetToBeDrawnWithoutBeingBoundAndKeepItsContent(backend, [&backend](IRenderTarget& target) { return ReadSdlGpuTarget(backend, target); });
        });
    }

    // SDL would end the process on a pass begun inside a pass
    TEST(SdlGpuTargetTest, ATargetCallThatCannotBeServedChangesNothing) {
        ForEachTargetBackend([](SdlGpuRendererBackend& backend) {
            EXPECT_FALSE(backend.CreateRenderTarget(0, kTargetHeight));
            EXPECT_FALSE(backend.CreateRenderTarget(kTargetWidth, kBeyondAnyDevice));
            const IntrusivePtr<IRenderTarget> target = backend.CreateRenderTarget(kWidth, kHeight);
            const Painter painter(backend, false);
            ASSERT_TRUE(target && painter.device);
            const IntrusivePtr<Mesh> whole = painter.Quad(-1.0f, -1.0f, 1.0f, 1.0f);

            // Between frames nothing is bound
            backend.SetRenderTarget(target.Get());
            ExpectOutputSize(backend, kWidth, kHeight);

            const PixelBuffer inside = CaptureFrame(backend, kBackground, [&] {
                backend.SetRenderTarget(nullptr);
                painter.device->BeginPass(LoadingPass(nullptr));
                backend.SetRenderTarget(target.Get());
                painter.Draw(*whole, kOrange);
                painter.device->EndPass();
            });
            ExpectPixel(inside, 8, 8, kOrange);

            const PixelBuffer unbound = CaptureFrame(backend, kBackground, [&] {
                backend.Clear(kGreen);
                backend.SetRenderTarget(target.Get());
                painter.device->BeginPass(LoadingPass(nullptr));
                // The target is unbound, and the open pass still draws into it
                backend.UnsetRenderTarget();
                painter.Draw(*whole, kPurple);
                painter.device->EndPass();
            });
            ExpectPixel(unbound, 8, 8, kBackground);
            ExpectPixel(ReadSdlGpuTarget(backend, *target), 8, 8, kPurple);
        });
    }

    TEST(SdlGpuTargetTest, ATargetCallInsideAPassIsSaidOnce) {
        ForEachTargetBackend([](SdlGpuRendererBackend& backend) { ExpectATargetCallInsideAPassToBeSaidOnce(backend); });
    }

    TEST(SdlGpuTargetTest, WhatOutlivesDestroyIsHarmlessAndTheBackendStartedAgainDraws3D) {
        ForEachSdlGpuBackend(kWidth, kHeight, [](SdlGpuRendererBackend& backend, SdlGpuDriver driver) {
            const IntrusivePtr<IGpuDevice> old(backend.GetGpuDevice());
            ASSERT_TRUE(old);
            const TintedCube oldCube(*old, kPurple);
            const IntrusivePtr<IGpuDepthTexture> oldDepth = old->CreateDepthTexture(kWidth, kHeight);
            const IntrusivePtr<IRenderTarget> oldTarget = backend.CreateRenderTarget(kWidth, kHeight);
            const Painter oldPainter(backend);
            ASSERT_TRUE(oldDepth && oldTarget && oldPainter.pipeline && oldPainter.white);
            Renderer3D renderer3D;
            ExpectPixel(CaptureFrame(backend, kBackground, [&] { oldCube.Render(backend, renderer3D); }), kWidth / 2, kHeight / 2, oldCube.ShownAt(kWidth, kHeight, kWidth / 2, kHeight / 2));

            // In the middle of a frame, with a target bound and a pass open on it
            backend.BeginFrame(kBackground);
            backend.SetRenderTarget(oldTarget.Get());
            old->BeginPass(LoadingPass(oldDepth.Get()));
            oldPainter.Draw(*oldCube.mesh, kOrange);
            backend.Destroy();

            EXPECT_EQ(backend.GetGpuDevice(), nullptr);
            EXPECT_NE(backend.GetNoGpuDeviceReason().find("not started"), String::npos);
            ExpectOutputSize(backend, 0, 0);
            EXPECT_FALSE(backend.CreateRenderTarget(kWidth, kHeight));
            backend.SetRenderTarget(oldTarget.Get());
            backend.UnsetRenderTarget();
            EXPECT_FALSE(old->CreateBuffer({BufferUsage::Vertex, sizeof(Vertex3D), {}}, {}));
            EXPECT_FALSE(old->CreateDepthTexture(kWidth, kHeight));
            EXPECT_FALSE(old->CreatePipeline(Renderer3D::MakeLitPipelineDesc()).has_value());
            old->EndPass();
            oldPainter.Paint(LoadingPass(oldDepth.Get()), *oldCube.mesh, kOrange);

            ASSERT_TRUE(backend.InitializeOffscreen(kWidth, kHeight, driver).has_value());
            ASSERT_NE(backend.GetGpuDevice(), nullptr);
            EXPECT_NE(backend.GetGpuDevice(), old.Get());
            Optional<CaptureResult> ofOldTarget;
            backend.RequestTargetCapture(oldTarget, GpuCapture::Into(ofOldTarget));
            EXPECT_TRUE(GpuCapture::IsError(ofOldTarget));
            const TintedCube newCube(*backend.GetGpuDevice(), kOrange);
            // What is left of the earlier start is neither drawn nor drawn into
            const PixelBuffer stale = CaptureFrame(backend, kBackground, [&] {
                oldCube.Render(backend, renderer3D);
                backend.SetRenderTarget(oldTarget.Get());
                ExpectOutputSize(backend, kWidth, kHeight);
                PassDesc pass = LoadingPass(nullptr);
                pass.target = oldTarget.Get();
                pass.colorLoadOp = PassLoadOp::Clear;
                pass.clearColor = kGreen;
                backend.GetGpuDevice()->BeginPass(pass);
                backend.GetGpuDevice()->EndPass();
            });
            ExpectPixel(stale, kWidth / 2, kHeight / 2, kBackground);
            const PixelBuffer image = CaptureFrame(backend, kBackground, [&] { newCube.Render(backend, renderer3D); });
            ExpectPixel(image, kWidth / 2, kHeight / 2, newCube.ShownAt(kWidth, kHeight, kWidth / 2, kHeight / 2));
            renderer3D.Reset();
            // The locals are released while the backend is started again: those of the earlier start must not reach its device
        });
    }

    TEST(SdlGpuTargetTest, ATargetCaptureHoldsTheTargetAtItsOwnSize) {
        ForEachTargetBackend([](SdlGpuRendererBackend& backend) { GpuCapture::ExpectATargetCaptureToHoldTheTargetAtItsOwnSize(backend); });
    }

    TEST(SdlGpuTargetTest, ATargetAndABackBufferRequestReplaceEachOther) {
        ForEachTargetBackend([](SdlGpuRendererBackend& backend) { GpuCapture::ExpectATargetAndABackBufferRequestToReplaceEachOther(backend); });
    }

    TEST(SdlGpuTargetTest, ATargetThatCannotBeReadIsAnError) {
        ForEachTargetBackend([](SdlGpuRendererBackend& backend) { GpuCapture::ExpectATargetThatCannotBeReadToBeAnError(backend); });
    }

    TEST(SdlGpuTargetTest, DestroyAnswersAPendingTargetCapture) {
        ForEachTargetBackend([](SdlGpuRendererBackend& backend) { GpuCapture::ExpectDestroyToAnswerAPendingTargetCapture(backend); });
    }

}  // namespace BECore::Tests
