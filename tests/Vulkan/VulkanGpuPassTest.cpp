#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/Render3D/Mesh.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <Common/GpuPassCases.h>
#include <Common/GpuQuads.h>
#include <CoreVulkan/Gpu/VulkanGpuDevice.h>
#include <CoreVulkan/VulkanMemory.h>
#include <CoreVulkan/VulkanRenderTarget.h>
#include <CoreVulkan/VulkanRendererBackend.h>
#include <Vulkan/VulkanTestSupport.h>

namespace BECore::Tests {

    using namespace GpuPass;

    namespace {

        constexpr int kFrames = VulkanRendererBackend::kMaxFramesInFlight + 1;

        /// The pixels of a render target a submitted frame has drawn
        PixelBuffer ReadTarget(VulkanRendererBackend& backend, IRenderTarget& target) {
            const auto& vkTarget = static_cast<const VulkanRenderTarget&>(target);
            const VulkanDevice& device = backend.GetVulkanDevice();
            PixelBuffer image;
            image.width = target.GetWidth();
            image.height = target.GetHeight();
            image.rgba.resize(static_cast<size_t>(image.width) * image.height * kPixelChannels);

            const VulkanBufferMemory readback =
                CreateBufferWithMemory(device, image.rgba.size(), VK_BUFFER_USAGE_TRANSFER_DST_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
            const VkCommandBuffer cmd = readback.buffer != VK_NULL_HANDLE ? device.BeginSingleTimeCommands(backend.GetCommandPool()) : VkCommandBuffer{VK_NULL_HANDLE};
            if (cmd == VK_NULL_HANDLE) {
                ADD_FAILURE() << "the target cannot be read back";
                return {};
            }

            VkImageMemoryBarrier barrier{};
            barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.image = vkTarget.GetImage();
            barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            // The layout a target is left in between passes: another one is a validation error here
            barrier.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            barrier.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
            barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);

            VkBufferImageCopy region{};
            region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            region.imageExtent = {image.width, image.height, 1};
            vkCmdCopyImageToBuffer(cmd, vkTarget.GetImage(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback.buffer, 1, &region);

            barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            barrier.srcAccessMask = 0;
            barrier.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);

            VkMemoryBarrier toHost{};
            toHost.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
            toHost.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            toHost.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &toHost, 0, nullptr, 0, nullptr);
            EXPECT_TRUE(device.EndSingleTimeCommands(backend.GetCommandPool(), cmd));

            void* mapped = nullptr;
            if (vkMapMemory(device.GetDevice(), readback.memory, 0, image.rgba.size(), 0, &mapped) == VK_SUCCESS) {
                // Blue first in the image, red first in a PixelBuffer
                const auto* bgra = static_cast<const uint8_t*>(mapped);
                for (size_t i = 0; i < image.rgba.size(); i += kPixelChannels) {
                    image.rgba[i] = bgra[i + 2];
                    image.rgba[i + 1] = bgra[i + 1];
                    image.rgba[i + 2] = bgra[i];
                    image.rgba[i + 3] = bgra[i + 3];
                }
            } else {
                ADD_FAILURE() << "the readback memory cannot be mapped";
            }
            vkDestroyBuffer(device.GetDevice(), readback.buffer, nullptr);
            vkFreeMemory(device.GetDevice(), readback.memory, nullptr);
            return image;
        }

        size_t FramebufferCount(VulkanRendererBackend& backend) {
            return static_cast<VulkanGpuDevice&>(*backend.GetGpuDevice()).GetResources().GetFramebuffers().GetCount();
        }

    }  // namespace

    TEST(VulkanGpuPassTest, APassIntoTheBoundTargetKeepsItsClearColourAndThe2DDrawsAroundIt) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) {
            const IntrusivePtr<IRenderTarget> target = backend.CreateRenderTarget(kTargetWidth, kTargetHeight);
            ASSERT_TRUE(target && backend.GetGpuDevice());
            const TintedCube cube(*backend.GetGpuDevice(), kPurple);
            Renderer3D renderer3D;
            for (int frame = 0; frame < kFrames; ++frame) {
                SCOPED_TRACE(::testing::Message() << "frame " << frame);
                const PixelBuffer back = CaptureFrame(backend, kBackground, [&] {
                    backend.Clear(kGreen);
                    backend.SetRenderTarget(target.Get());
                    backend.DrawFilledRect(0.0f, 0.0f, 8.0f, kTargetHeight, kOrange);
                    cube.Render(backend, renderer3D);
                    // The target is the output still
                    EXPECT_EQ(backend.GetOutputWidth(), static_cast<float>(kTargetWidth));
                    backend.DrawFilledRect(kTargetWidth - 8.0f, 0.0f, 8.0f, kTargetHeight, kYellow);
                    backend.DrawFilledRect(23.0f, 15.0f, 3.0f, 3.0f, kGrey);
                    backend.UnsetRenderTarget();
                    EXPECT_EQ(backend.GetOutputWidth(), static_cast<float>(kWidth));
                });
                ExpectPixel(back, 4, 4, kBackground);
                ExpectPixel(back, 24, 16, kBackground);

                const PixelBuffer drawn = ReadTarget(backend, *target);
                ExpectPixel(drawn, 3, 16, kOrange);
                ExpectPixel(drawn, kTargetWidth - 4, 16, kYellow);
                ExpectPixel(drawn, 20, 16, kPurple);
                ExpectPixel(drawn, 24, 16, kGrey);
                ExpectPixel(drawn, 24, 2, kGreen);
                ExpectPixel(drawn, 12, 16, kGreen);
            }
        });
    }

    TEST(VulkanGpuPassTest, AnExplicitTargetIsDrawnWithoutBeingBoundAndKeepsItsContent) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) {
            const IntrusivePtr<IRenderTarget> target = backend.CreateRenderTarget(kTargetWidth, kTargetHeight);
            const IntrusivePtr<IRenderTarget> bound = backend.CreateRenderTarget(kTargetWidth, kTargetHeight);
            const Painter painter(backend);
            ASSERT_TRUE(target && bound && painter.device);
            const IntrusivePtr<IGpuDepthTexture> depth = painter.device->CreateDepthTexture(kTargetWidth, kTargetHeight);
            const IntrusivePtr<Mesh> leftHalf = painter.Quad(-1.0f, -1.0f, 0.0f, 1.0f);
            const IntrusivePtr<Mesh> bottomRight = painter.Quad(0.0f, -1.0f, 1.0f, 0.0f);
            const IntrusivePtr<Mesh> topRight = painter.Quad(0.5f, 0.5f, 1.0f, 1.0f);
            PassDesc pass = LoadingPass(depth.Get());
            pass.target = target.Get();
            // Nothing has been drawn into the target, so the first load clears it to this
            pass.clearColor = kPurple;

            const PixelBuffer back = CaptureFrame(backend, kBackground, [&] {
                backend.DrawFilledRect(0.0f, 0.0f, 8.0f, 8.0f, kOrange);
                painter.Paint(pass, *leftHalf, kGreen);
                EXPECT_EQ(backend.GetOutputWidth(), static_cast<float>(kWidth));
                backend.DrawFilledRect(16.0f, 0.0f, 8.0f, 8.0f, kYellow);
            });
            ExpectPixel(back, 4, 4, kOrange);
            ExpectPixel(back, 20, 4, kYellow);
            ExpectPixel(back, 12, 30, kBackground);
            PixelBuffer drawn = ReadTarget(backend, *target);
            ExpectPixel(drawn, 8, 16, kGreen);
            ExpectPixel(drawn, 40, 16, kPurple);

            pass.clearColor = kGrey;
            CaptureFrame(backend, kBackground, [&] { painter.Paint(pass, *bottomRight, kOrange); });
            drawn = ReadTarget(backend, *target);
            ExpectPixel(drawn, 8, 16, kGreen);
            ExpectPixel(drawn, 40, 8, kPurple);
            ExpectPixel(drawn, 40, 24, kOrange);

            // While another target is bound: the pass goes where it says, and the 2D draws stay with the bound one
            CaptureFrame(backend, kBackground, [&] {
                backend.Clear(kGrey);
                backend.SetRenderTarget(bound.Get());
                backend.DrawFilledRect(0.0f, 0.0f, 8.0f, 8.0f, kOrange);
                painter.Paint(pass, *topRight, kYellow);
                backend.DrawFilledRect(16.0f, 0.0f, 8.0f, 8.0f, kGreen);
                backend.UnsetRenderTarget();
            });
            drawn = ReadTarget(backend, *target);
            ExpectPixel(drawn, 44, 3, kYellow);
            ExpectPixel(drawn, 8, 16, kGreen);
            const PixelBuffer other = ReadTarget(backend, *bound);
            ExpectPixel(other, 4, 4, kOrange);
            ExpectPixel(other, 20, 4, kGreen);
            ExpectPixel(other, 44, 3, kGrey);
        });
    }

    TEST(VulkanGpuPassTest, A3DPassThatLoadsKeepsThe2DDrawsBeforeItAndTakesTheOnesAfter) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) {
            const Painter painter(backend);
            ASSERT_TRUE(painter.device);
            const IntrusivePtr<IGpuDepthTexture> depth = painter.device->CreateDepthTexture(kWidth, kHeight);
            const IntrusivePtr<Mesh> middle = painter.Quad(-0.25f, -0.5f, 0.25f, 0.5f);
            for (int frame = 0; frame < kFrames; ++frame) {
                SCOPED_TRACE(::testing::Message() << "frame " << frame);
                const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
                    backend.DrawFilledRect(4.0f, 4.0f, 8.0f, 8.0f, kOrange);
                    painter.Paint(LoadingPass(depth.Get()), *middle, kGreen);
                    backend.DrawFilledRect(48.0f, 4.0f, 8.0f, 8.0f, kYellow);
                    painter.Paint(LoadingPass(depth.Get()), *middle, kPurple);
                    backend.DrawFilledRect(30.0f, 22.0f, 4.0f, 4.0f, kGrey);
                });
                ExpectPixel(image, 8, 8, kOrange);
                ExpectPixel(image, 52, 8, kYellow);
                ExpectPixel(image, 26, 24, kPurple);
                ExpectPixel(image, 32, 24, kGrey);
                ExpectPixel(image, 8, 40, kBackground);
            }
        });
    }

    TEST(VulkanGpuPassTest, PassesThatShareADepthTextureAndLoadItHideWhatIsBehind) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) { ExpectPassesThatShareADepthTextureToHideWhatIsBehind(backend); });
    }

    TEST(VulkanGpuPassTest, ADepthOnlyPassWritesTheDepthThatAColorPassLoads) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) { ExpectADepthOnlyPassToWriteTheDepthThatAColorPassLoads(backend, VulkanRendererBackend::kMaxFramesInFlight); });
    }

    TEST(VulkanGpuPassTest, ADepthOnlyPassKeepsThe2DDrawsAroundItOnTheBackBuffer) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) {
            const Painter painter(backend);
            ASSERT_TRUE(painter.device);
            const DepthPainter depthPainter(*painter.device);
            // Of a size of its own: the pass takes it from the texture, not from the output
            const IntrusivePtr<IGpuDepthTexture> depth = painter.device->CreateDepthTexture(kWidth * 2, kHeight / 2);
            const IntrusivePtr<Mesh> whole = painter.Quad(-1.0f, -1.0f, 1.0f, 1.0f);

            for (int frame = 0; frame < kFrames; ++frame) {
                SCOPED_TRACE(::testing::Message() << "frame " << frame);
                const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
                    backend.DrawFilledRect(4.0f, 4.0f, 8.0f, 8.0f, kOrange);
                    depthPainter.Paint(*depth, *whole);
                    EXPECT_EQ(backend.GetOutputWidth(), static_cast<float>(kWidth));
                    backend.DrawFilledRect(48.0f, 4.0f, 8.0f, 8.0f, kYellow);
                    // And the last thing of the frame
                    depthPainter.Paint(*depth, *whole);
                });
                ExpectPixel(image, 8, 8, kOrange);
                ExpectPixel(image, 52, 8, kYellow);
                ExpectPixel(image, 32, 24, kBackground);
                ExpectPixel(image, 56, 40, kBackground);
            }
        });
    }

    TEST(VulkanGpuPassTest, ADepthOnlyPassKeepsTheBoundTargetAndTheColorPassThatLoadsAfterIt) {
        ForEachOffscreenBackend(kWidth, kHeight, [](VulkanRendererBackend& backend) {
            const IntrusivePtr<IRenderTarget> target = backend.CreateRenderTarget(kTargetWidth, kTargetHeight);
            const Painter painter(backend);
            ASSERT_TRUE(target && painter.device);
            const DepthPainter depthPainter(*painter.device);
            const IntrusivePtr<IGpuDepthTexture> depth = painter.device->CreateDepthTexture(kTargetWidth, kTargetHeight);
            const IntrusivePtr<IGpuDepthTexture> other = painter.device->CreateDepthTexture(kWidth, kHeight);
            const IntrusivePtr<Mesh> leftHalf = painter.Quad(-1.0f, -1.0f, 0.0f, 1.0f, 0.3f);
            const IntrusivePtr<Mesh> middle = painter.Quad(-0.5f, -0.5f, 0.5f, 0.5f, 0.7f);

            for (int frame = 0; frame < kFrames; ++frame) {
                SCOPED_TRACE(::testing::Message() << "frame " << frame);
                const PixelBuffer back = CaptureFrame(backend, kBackground, [&] {
                    backend.Clear(kGreen);
                    backend.SetRenderTarget(target.Get());
                    backend.DrawFilledRect(0.0f, 0.0f, 8.0f, 8.0f, kOrange);
                    depthPainter.Paint(*other, *middle);
                    backend.DrawFilledRect(40.0f, 0.0f, 8.0f, 8.0f, kYellow);
                    depthPainter.Paint(*depth, *leftHalf);
                    // The left half of the quad lies behind what the depth-only pass wrote
                    painter.Paint(LoadingPass(depth.Get(), PassLoadOp::Load), *middle, kPurple);
                    depthPainter.Paint(*other, *middle);
                    backend.DrawFilledRect(40.0f, 24.0f, 8.0f, 8.0f, kGrey);
                    EXPECT_EQ(backend.GetOutputWidth(), static_cast<float>(kTargetWidth));
                    backend.UnsetRenderTarget();
                });
                ExpectPixel(back, 32, 24, kBackground);

                const PixelBuffer drawn = ReadTarget(backend, *target);
                ExpectPixel(drawn, 4, 4, kOrange);
                ExpectPixel(drawn, 44, 4, kYellow);
                ExpectPixel(drawn, 44, 28, kGrey);
                ExpectPixel(drawn, 18, 16, kGreen);
                ExpectPixel(drawn, 30, 16, kPurple);
                ExpectPixel(drawn, 4, 28, kGreen);
            }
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
            ExpectPixel(smallImage, kTargetWidth / 2, kTargetHeight / 2, kPurple);
            ExpectPixel(smallImage, 2, 2, kGreen);
            const PixelBuffer largeImage = ReadTarget(backend, *large);
            ExpectPixel(largeImage, kTargetWidth, kTargetHeight, kPurple);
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
            ExpectABrokenCallToBeDroppedWithoutHarmToTheDrawsThatFollow(
                backend, [&backend](IRenderTarget& target) { return ReadTarget(backend, target); },
                // The 2D draws go on to the back buffer
                [](const PixelBuffer& after) { ExpectPixel(after, 44, 12, kYellow); });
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
            ExpectPixel(CaptureFrame(*backend, kBackground, [&] { oldCube.Render(*backend, renderer3D); }), kWidth / 2, kHeight / 2, kPurple);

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
                ExpectPixel(image, kWidth / 2, kHeight / 2, kOrange);
                renderer3D.Reset();
            }
            backend->Destroy();
        });
    }

}  // namespace BECore::Tests
