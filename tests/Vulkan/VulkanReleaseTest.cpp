#include <BECore/Renderer/Gpu/IGpuDevice.h>
#include <Common/GpuPassCases.h>
#include <Common/GpuSamplingCases.h>
#include <CoreVulkan/Gpu/VulkanGpuDevice.h>
#include <Vulkan/VulkanTestSupport.h>

// What a frame may still read must outlive its last handle. The pending count tells it without the validation layer, which tells the
// rest where it is installed (CMakeLists.txt of this folder)

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kSide = 8;
        const Color kRed{255, 0, 0, 255};
        const Color kGreen{0, 255, 0, 255};

        const VulkanRetireQueue& RetireQueueOf(VulkanRendererBackend& backend) {
            return static_cast<VulkanGpuDevice&>(*backend.GetGpuDevice()).GetResources().GetRetireQueue();
        }

        size_t CountPending(VulkanRendererBackend& backend) {
            return RetireQueueOf(backend).GetPendingCount();
        }

        void PresentEmptyFrame(VulkanRendererBackend& backend) {
            backend.BeginFrame(GpuSampling::kBackground);
            backend.Present();
        }

        IntrusivePtr<IGpuBuffer> MakeVertexBuffer(VulkanRendererBackend& backend) {
            const Array<Vertex3D, 3> vertices{};
            BufferDesc desc;
            desc.usage = BufferUsage::Vertex;
            desc.size = sizeof(vertices);
            return backend.GetGpuDevice()->CreateBuffer(desc, BytesOf(vertices));
        }

        /// A copy in a retire queue that runs when the case says: its fence signals in Finish() and not before
        struct HeldCopy {
            explicit HeldCopy(const VulkanDevice& vulkanDevice) : device(vulkanDevice) {
                VkFenceCreateInfo info{};
                info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
                EXPECT_EQ(vkCreateFence(device.GetDevice(), &info, nullptr, &handles.fence), VK_SUCCESS);
            }
            void Finish() const {
                EXPECT_EQ(vkQueueSubmit(device.GetGraphicsQueue(), 0, nullptr, handles.fence), VK_SUCCESS);
                EXPECT_EQ(vkQueueWaitIdle(device.GetGraphicsQueue()), VK_SUCCESS);
            }

            const VulkanDevice& device;
            VulkanGpuHandles handles;
        };

        /// A queue of two slots on the device of each adapter, destroyed after @p body
        void ForEachRetireQueue(FunctionRef<void(const VulkanDevice& device, VulkanRetireQueue& queue)> body) {
            ForEachOffscreenBackend(kSide, kSide, [&body](VulkanRendererBackend& backend) {
                VulkanRetireQueue queue;
                queue.Initialize(backend.GetVulkanDevice().GetDevice(), 2, 0);
                body(backend.GetVulkanDevice(), queue);
                queue.Destroy();
            });
        }

        void ReleaseOne(VulkanRetireQueue& queue) {
            const VulkanOwnedHandles released(queue, {});
        }

        IntrusivePtr<ITexture> MakePlainTexture(VulkanRendererBackend& backend, const Color& color) {
            const Array<uint8_t, kPixelChannels> pixel{color.r, color.g, color.b, color.a};
            return backend.CreateTexture(pixel.data(), 1, 1);
        }

        /// @p first in the left square and @p second in the right one. The second draw leaves nobody but the caller holding @p first
        void DrawPair(VulkanRendererBackend& backend, ITexture& first, ITexture& second) {
            backend.DrawTexture(first, nullptr, 0, 0, kSide, kSide);
            backend.DrawTexture(second, nullptr, kSide, 0, kSide, kSide);
            backend.Flush();
        }

    }  // namespace

    TEST(VulkanReleaseTest, ATextureReleasedInTheOpenFrameIsStillDrawnByIt) {
        ForEachOffscreenBackend(kSide * 2, kSide, [](VulkanRendererBackend& backend) {
            IntrusivePtr<ITexture> released = MakePlainTexture(backend, kRed);
            const IntrusivePtr<ITexture> kept = MakePlainTexture(backend, kGreen);
            ASSERT_TRUE(released && kept);

            const PixelBuffer image = CaptureFrame(backend, GpuSampling::kBackground, [&] {
                DrawPair(backend, *released, *kept);
                const size_t before = CountPending(backend);
                released = {};
                EXPECT_GT(CountPending(backend), before);
            });
            ExpectPixel(image, kSide / 2, kSide / 2, kRed);
            ExpectPixel(image, kSide + kSide / 2, kSide / 2, kGreen);
        });
    }

    TEST(VulkanReleaseTest, ATextureReleasedBetweenFramesWaitsForTheNextFrameOfItsSlot) {
        ForEachOffscreenBackend(kSide * 2, kSide, [](VulkanRendererBackend& backend) {
            IntrusivePtr<ITexture> released = MakePlainTexture(backend, kRed);
            const IntrusivePtr<ITexture> kept = MakePlainTexture(backend, kGreen);
            ASSERT_TRUE(released && kept);
            const auto frame = [&](ITexture& first) {
                backend.BeginFrame(GpuSampling::kBackground);
                DrawPair(backend, first, *kept);
                backend.Present();
            };

            // Past what the first frames of the slots leave behind of their own
            for (int i = 0; i < VulkanRendererBackend::kMaxFramesInFlight; ++i) {
                frame(*released);
            }
            const size_t before = CountPending(backend);
            released = {};
            EXPECT_GT(CountPending(backend), before);

            // The frame of another slot says nothing about the one that drew the texture
            frame(*kept);
            EXPECT_GT(CountPending(backend), before);
            for (int i = 1; i < VulkanRendererBackend::kMaxFramesInFlight; ++i) {
                frame(*kept);
            }
            EXPECT_EQ(CountPending(backend), before);
        });
    }

    TEST(VulkanReleaseTest, TheSetOfASamplingWaitsForTheFrameLikeItsImage) {
        ForEachOffscreenBackend(GpuSampling::kWidth, GpuSampling::kHeight, [](VulkanRendererBackend& backend) {
            const GpuSampling::Painter painter(backend);
            IntrusivePtr<ITexture> released = GpuSampling::MakeTexelPicture(backend);
            const IntrusivePtr<ITexture> kept = GpuSampling::MakeTexelPicture(backend);
            ASSERT_TRUE(painter.pipeline && released && kept);
            const TextureWrapping repeat{TextureWrap::Repeat, TextureWrap::Repeat};

            const PixelBuffer image = CaptureFrame(backend, GpuSampling::kBackground, [&] {
                painter.BeginPass();
                painter.device->SetTexture(0, *released, TextureSampling{repeat});
                painter.DrawTiles(0);
                painter.device->SetTexture(0, *kept);
                painter.DrawTiles(GpuSampling::kQuadSide);
                painter.device->EndPass();
                const size_t before = CountPending(backend);
                released = {};
                // The image with its own set, and the set of the sampling
                EXPECT_EQ(CountPending(backend), before + 2);
            });
            GpuSampling::ExpectTiles(image, 0, repeat);
        });
    }

    TEST(VulkanReleaseTest, ATargetReleasedInTheOpenFrameStaysUntilTheFrameIsDone) {
        ForEachOffscreenBackend(GpuSampling::kWidth, GpuSampling::kHeight, [](VulkanRendererBackend& backend) {
            const GpuSampling::Painter painter(backend);
            IntrusivePtr<IRenderTarget> released = backend.CreateRenderTarget(kSide, kSide);
            ASSERT_TRUE(painter.pipeline && released);

            const PixelBuffer image = CaptureFrame(backend, GpuSampling::kBackground, [&] {
                backend.SetRenderTarget(released.Get());
                backend.DrawFilledRect(0, 0, kSide, kSide, kRed);
                backend.UnsetRenderTarget();
                // A pass of the device makes a framebuffer of its own for the target
                painter.BeginPass(released.Get());
                painter.device->EndPass();
                const size_t before = CountPending(backend);
                released = {};
                // The objects of the target and that framebuffer
                EXPECT_EQ(CountPending(backend), before + 2);
            });
            // The frame that drew into the target was submitted
            ExpectPixel(image, 0, 0, GpuSampling::kBackground);
        });
    }

    // A viewport resized every frame: each new target has its clear on the way, and the one before it is drawn by a frame in flight. The
    // validation layer tells of an object destroyed under either
    TEST(VulkanReleaseTest, TargetsRemadeEveryFrameAreDestroyedByLaterFrames) {
        ForEachOffscreenBackend(GpuSampling::kWidth, GpuSampling::kHeight, [](VulkanRendererBackend& backend) {
            constexpr uint32_t kResizes = 8;
            const auto frame = [&](IRenderTarget* target) {
                backend.BeginFrame(GpuSampling::kBackground);
                if (target != nullptr) {
                    backend.SetRenderTarget(target);
                    backend.DrawFilledRect(0, 0, kSide, kSide, kRed);
                    backend.UnsetRenderTarget();
                }
                backend.Present();
            };
            const auto turnEverySlot = [&] {
                for (int i = 0; i < VulkanRendererBackend::kMaxFramesInFlight; ++i) {
                    frame(nullptr);
                }
            };
            turnEverySlot();
            const size_t before = CountPending(backend);

            // Released as soon as it is made
            ASSERT_TRUE(backend.CreateRenderTarget(kSide, kSide));
            IntrusivePtr<IRenderTarget> target;
            for (uint32_t i = 0; i < kResizes; ++i) {
                target = backend.CreateRenderTarget(kSide + i, kSide);
                ASSERT_TRUE(target);
                frame(target.Get());
            }
            target = {};
            backend.WaitIdle();  // every clear has run, so nothing waits past the turn of its slot
            turnEverySlot();
            EXPECT_EQ(CountPending(backend), before);
        });
    }

    // A buffer made and released between two frames: the fence of its slot was submitted before the copy into it
    TEST(VulkanReleaseTest, AnObjectReleasedAfterACopyWasSubmittedOutlivesTheCopy) {
        ForEachRetireQueue([](const VulkanDevice& device, VulkanRetireQueue& queue) {
            const HeldCopy copy(device);
            ReleaseOne(queue);
            queue.AddCopy(copy.handles);
            ReleaseOne(queue);

            queue.BeginFrame(1);
            queue.BeginFrame(0);
            EXPECT_EQ(queue.GetPendingCount(), 1u) << "the one released before the copy is gone, the other is not";
            EXPECT_EQ(queue.GetCopyCount(), 1u);

            copy.Finish();
            queue.BeginFrame(1);
            EXPECT_EQ(queue.GetCopyCount(), 0u);
            EXPECT_EQ(queue.GetPendingCount(), 1u);
            queue.BeginFrame(0);
            EXPECT_EQ(queue.GetPendingCount(), 0u);
        });
    }

    TEST(VulkanReleaseTest, ALaterCopyDestroysTheFinishedOnesWithoutAFrame) {
        ForEachRetireQueue([](const VulkanDevice& device, VulkanRetireQueue& queue) {
            const HeldCopy first(device);
            const HeldCopy second(device);
            const HeldCopy third(device);
            queue.AddCopy(first.handles);
            queue.AddCopy(second.handles);
            EXPECT_EQ(queue.GetCopyCount(), 2u);
            first.Finish();
            queue.AddCopy(third.handles);
            EXPECT_EQ(queue.GetCopyCount(), 2u);
            second.Finish();
            third.Finish();
        });
    }

    // The validation layer tells of a buffer destroyed under its copy, and of a copy's objects left behind
    TEST(VulkanReleaseTest, BuffersMadeAndReleasedBetweenFramesAreGoneAfterTheFrames) {
        ForEachOffscreenBackend(kSide, kSide, [](VulkanRendererBackend& backend) {
            constexpr int kRounds = 8;
            constexpr int kBuffers = 100;
            const size_t before = CountPending(backend);
            for (int round = 0; round < kRounds; ++round) {
                for (int i = 0; i < kBuffers; ++i) {
                    ASSERT_TRUE(MakeVertexBuffer(backend));
                }
                PresentEmptyFrame(backend);
            }
            // The turn of a slot covers every submit before the last one of the slot
            for (int i = 0; i <= VulkanRendererBackend::kMaxFramesInFlight; ++i) {
                PresentEmptyFrame(backend);
            }
            EXPECT_EQ(RetireQueueOf(backend).GetCopyCount(), 0u);
            EXPECT_EQ(CountPending(backend), before);
        });
    }

    TEST(VulkanReleaseTest, ABufferMadeInTheOpenFrameIsDrawnByIt) {
        ForEachOffscreenBackend(GpuPass::kWidth, GpuPass::kHeight, [](VulkanRendererBackend& backend) {
            const GpuPass::Painter painter(backend, false);
            ASSERT_TRUE(painter.pipeline);
            const PixelBuffer image = CaptureFrame(backend, GpuPass::kBackground, [&] {
                // Opens the pass of the frame, so that its command buffer is older than the copies
                backend.DrawFilledRect(0, 0, kSide, kSide, GpuPass::kGreen);
                backend.Flush();
                const IntrusivePtr<Mesh> quad = painter.Quad(0.0f, -1.0f, 1.0f, 1.0f);
                ASSERT_TRUE(quad);
                painter.Paint(GpuPass::LoadingPass(nullptr), *quad, GpuPass::kOrange);
            });
            ExpectPixel(image, GpuPass::kWidth * 3 / 4, GpuPass::kHeight / 2, GpuPass::kOrange);
            ExpectPixel(image, GpuPass::kWidth / 4, GpuPass::kHeight / 2, GpuPass::kBackground);
        });
    }

    // The validation layer tells of an object of the target that Destroy() leaves behind
    TEST(VulkanReleaseTest, ATargetMayOutliveItsBackend) {
        IntrusivePtr<IRenderTarget> kept;
        ForEachOffscreenBackend(GpuSampling::kWidth, GpuSampling::kHeight, [&kept](VulkanRendererBackend& backend) {
            const GpuSampling::Painter painter(backend);
            kept = backend.CreateRenderTarget(kSide, kSide);
            ASSERT_TRUE(painter.pipeline && kept);
            // The target then holds the GPU device, and the device a framebuffer of it
            CaptureFrame(backend, GpuSampling::kBackground, [&] {
                painter.BeginPass(kept.Get());
                painter.device->EndPass();
            });
        });
    }

}  // namespace BECore::Tests
