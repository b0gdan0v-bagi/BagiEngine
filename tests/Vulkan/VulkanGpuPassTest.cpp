#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/Render3D/Mesh.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <Common/GpuPassCases.h>
#include <CoreVulkan/Gpu/VulkanGpuDevice.h>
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

    TEST(VulkanGpuPassTest, APassIntoTheBoundTargetKeepsItsClearColourAndThe2DDrawsAroundIt) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) {
            ExpectAPassIntoTheBoundTargetToKeepItsClearColourAndThe2DDrawsAroundIt(backend, VulkanRendererBackend::kMaxFramesInFlight,
                                                                                   [&backend](IRenderTarget& target) { return ReadTarget(backend, target); });
        });
    }

    TEST(VulkanGpuPassTest, AnExplicitTargetIsDrawnWithoutBeingBoundAndKeepsItsContent) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) {
            ExpectAnExplicitTargetToBeDrawnWithoutBeingBoundAndKeepItsContent(backend, [&backend](IRenderTarget& target) { return ReadTarget(backend, target); });
        });
    }

    TEST(VulkanGpuPassTest, A3DPassThatLoadsKeepsThe2DDrawsBeforeItAndTakesTheOnesAfter) {
        ForEachOffscreenBackend(kWidth, kHeight,
                                [](VulkanRendererBackend& backend) { ExpectA3DPassThatLoadsToKeepThe2DDrawsBeforeItAndTakeTheOnesAfter(backend, VulkanRendererBackend::kMaxFramesInFlight); });
    }

    TEST(VulkanGpuPassTest, ATargetCallInsideAPassIsSaidOnce) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) { ExpectATargetCallInsideAPassToBeSaidOnce(backend); });
    }

    TEST(VulkanGpuPassTest, PassesThatShareADepthTextureAndLoadItHideWhatIsBehind) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) { ExpectPassesThatShareADepthTextureToHideWhatIsBehind(backend); });
    }

    TEST(VulkanGpuPassTest, ADepthOnlyPassWritesTheDepthThatAColorPassLoads) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) { ExpectADepthOnlyPassToWriteTheDepthThatAColorPassLoads(backend, VulkanRendererBackend::kMaxFramesInFlight); });
    }

    TEST(VulkanGpuPassTest, ADepthOnlyPassKeepsThe2DDrawsAroundItOnTheBackBuffer) {
        ForEachOffscreenBackend(kWidth, kHeight,
                                [](VulkanRendererBackend& backend) { ExpectADepthOnlyPassToKeepThe2DDrawsAroundItOnTheBackBuffer(backend, VulkanRendererBackend::kMaxFramesInFlight); });
    }

    TEST(VulkanGpuPassTest, ADepthOnlyPassKeepsTheBoundTargetAndTheColorPassThatLoadsAfterIt) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) {
            ExpectADepthOnlyPassToKeepTheBoundTargetAndTheColorPassThatLoadsAfterIt(backend, VulkanRendererBackend::kMaxFramesInFlight,
                                                                                    [&backend](IRenderTarget& target) { return ReadTarget(backend, target); });
        });
    }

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

    TEST(VulkanGpuPassTest, ShortIndicesReadFromTheFirstIndexWithTheVertexOffsetAdded) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) { ExpectShortIndicesToReadFromTheFirstIndexWithTheVertexOffsetAdded(backend); });
    }

    TEST(VulkanGpuPassTest, AnAddAndAMultiplyPipelineCombineWithWhatIsThereInLinearLight) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) { ExpectAnAddAndAMultiplyPipelineToCombineInLinearLight(backend); });
    }

    TEST(VulkanGpuPassTest, ViewportAndScissorAreInTargetPixelsFromTheTopAndCutToTheTarget) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) { ExpectViewportAndScissorInTargetPixelsFromTheTopAndCutToTheTarget(backend); });
    }

    TEST(VulkanGpuPassTest, The2DPathDrawsBatchesIntoAPassOfTheDevice) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) { ExpectThe2DPathToDrawBatchesIntoAPassOfTheDevice(backend, VulkanRendererBackend::kMaxFramesInFlight); });
    }

    TEST(VulkanGpuPassTest, EverySetOfFrameGeometryOfAPassIsDrawnAsItWasHanded) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) {
            ExpectEverySetOfFrameGeometryToBeDrawnAsItWasHanded(
                backend, VulkanRendererBackend::kMaxFramesInFlight, [&backend](IRenderTarget& target) { return ReadTarget(backend, target); },
                [&backend] { return static_cast<VulkanGpuDevice&>(*backend.GetGpuDevice()).GetFrameGeometryCapacity(); });
        });
    }

    TEST(VulkanGpuPassTest, ABrokenCallIsDroppedWithoutHarmToTheDrawsThatFollow) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) {
            ExpectABrokenCallToBeDroppedWithoutHarmToTheDrawsThatFollow(backend, [&backend](IRenderTarget& target) { return ReadTarget(backend, target); });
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

            // A target is released before Destroy(), here while it is bound in a frame that is never presented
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
            EXPECT_FALSE(old->CreatePipeline(Renderer3D::MakeLitPipelineDesc()).has_value());
            old->BeginPass(LoadingPass(oldDepth.Get()));
            old->SetVertexBuffer(oldCube.mesh->GetVertexBuffer());
            old->DrawIndexed(kQuadIndexCount, 0, 0);
            old->EndPass();

            ASSERT_TRUE(backend->InitializeOffscreen(kWidth, kHeight, adapter).has_value());
            ASSERT_NE(backend->GetGpuDevice(), nullptr);
            EXPECT_NE(backend->GetGpuDevice(), old.Get());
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
