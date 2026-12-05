#include <BECore/Math/Mat4.h>
#include <CoreVulkan/VulkanRendererBackend.h>
#include <Vulkan/VulkanGpuTestSupport.h>
#include <Vulkan/VulkanTestSupport.h>
#include <cmath>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kSize = 64;
        // Half the output: with the light's matrix of the Receiver a texel of it is a pixel
        constexpr uint32_t kMapSize = kSize / 2;
        constexpr uint32_t kShadowSlot = 1;
        constexpr float kAmbient = 0.2f;
        constexpr float kLight = 0.6f;
        constexpr float kBias = 0.02f;
        constexpr float kLambert = 0.8f;
        constexpr float kReceiverDepth = 0.5f;
        constexpr float kOccluderDepth = 0.25f;
        constexpr float kLit = 1.0f;
        constexpr float kShadowed = 0.0f;
        constexpr int kFrames = 2 * VulkanRendererBackend::kMaxFramesInFlight + 1;

        const Color kBackground{40, 90, 200, 255};

        /// The grey a white surface at the angle @p lambert to the light shows when the share @p lit of the directional light reaches it
        Color Shade(float lit, float lambert = kLambert) {
            const uint8_t value = LinearToSrgb(kAmbient + kLight * lambert * lit);
            return {value, value, value, 255};
        }

        /// A white quad over the whole output, drawn with the shadowed lit pipeline. The camera is clip space itself; the light sees it twice
        /// as large, so the shadow map covers the middle half of the output each way.
        struct Receiver {
            Receiver(VulkanRendererBackend& backend, IGpuDevice& gpu)
                : device(gpu), quad(Mesh::Create(gpu, QuadData(-1.0f, -1.0f, 1.0f, 1.0f, kReceiverDepth))), screenDepth(gpu.CreateDepthTexture(kSize, kSize)) {
                std::expected<IntrusivePtr<IGpuPipeline>, String> made = device.CreatePipeline(Renderer3D::MakeShadowedLitPipelineDesc());
                EXPECT_TRUE(made.has_value()) << made.error().c_str();
                if (made) {
                    pipeline = std::move(*made);
                }
                const Array<uint8_t, kPixelChannels> pixel{255, 255, 255, 255};
                white = backend.CreateTexture(pixel.data(), 1, 1);

                constants.lit.viewProjection = Mat4::Identity();
                constants.lit.lightColor = Vec4(kLight, kLight, kLight, 1.0f);
                constants.lit.ambientColor = Vec4(kAmbient, kAmbient, kAmbient, 1.0f);
                constants.lightViewProjection = Mat4::Scale(Vec3{2.0f, 2.0f, 1.0f});
                SetLambert(kLambert);
            }

            /// Turns the light: the quad faces the camera
            void SetLambert(float lambert) {
                constants.lit.lightDirection = Vec4(std::sqrt(1.0f - lambert * lambert), 0.0f, lambert, 0.0f);
            }

            /// Inside an open pass, with a depth attachment
            void Draw(IGpuDepthTexture& map) {
                constants.shadowParams = Vec4(1.0f / static_cast<float>(map.GetWidth()), kBias, 0.0f, 0.0f);
                device.SetPipeline(*pipeline);
                device.SetConstants(ConstantsSlot::Frame, BytesOf(constants));
                const DrawConstants draw{Mat4::Identity(), Vec4(1.0f, 1.0f, 1.0f, 1.0f)};
                device.SetConstants(ConstantsSlot::Draw, BytesOf(draw));
                device.SetVertexBuffer(quad->GetVertexBuffer());
                device.SetIndexBuffer(quad->GetIndexBuffer(), Mesh::GetIndexType());
                device.SetTexture(0, *white);
                device.SetDepthTexture(kShadowSlot, map);
                device.DrawIndexed(quad->IndexCount(), 0, 0);
            }

            /// A pass over the output that draws the quad under @p map
            void Paint(IGpuDepthTexture& map) {
                PassDesc pass;
                pass.colorLoadOp = PassLoadOp::Load;
                pass.depth = PassDepth{screenDepth.Get(), PassLoadOp::Clear, 1.0f};
                device.BeginPass(pass);
                Draw(map);
                device.EndPass();
            }

            IGpuDevice& device;
            IntrusivePtr<Mesh> quad;
            IntrusivePtr<IGpuDepthTexture> screenDepth;
            IntrusivePtr<IGpuPipeline> pipeline;
            IntrusivePtr<ITexture> white;
            ShadowedFrameConstants constants;
        };

        /// An occluder over the top left quarter of the map, which the Receiver shows left of and above the middle of the output
        IntrusivePtr<Mesh> TopLeftOccluder(IGpuDevice& device) {
            return Mesh::Create(device, QuadData(-1.0f, 0.0f, 0.0f, 1.0f, kOccluderDepth));
        }

        void ExpectTopLeftShadow(const PixelBuffer& image) {
            ExpectPixel(image, 24, 24, Shade(kShadowed));
            // The other quarters of the map: a flipped axis puts the shadow into one of them
            ExpectPixel(image, 40, 24, Shade(kLit));
            ExpectPixel(image, 24, 40, Shade(kLit));
            ExpectPixel(image, 40, 40, Shade(kLit));
            // Outside the map, the corner next to the occluder too: a clamped sample would find it there
            ExpectPixel(image, 8, 8, Shade(kLit));
            ExpectPixel(image, 56, 8, Shade(kLit));
            ExpectPixel(image, 8, 56, Shade(kLit));
            ExpectPixel(image, 56, 56, Shade(kLit));
        }

    }  // namespace

    TEST(VulkanGpuShadowPixelTest, WhatADepthOnlyPassPutIntoTheMapIsDarkAndTheRestLit) {
        ForEachOffscreenBackend(kSize, kSize, [](VulkanRendererBackend& backend) {
            IGpuDevice* device = backend.GetGpuDevice();
            ASSERT_NE(device, nullptr);
            const DepthPainter depthPainter(*device);
            Receiver receiver(backend, *device);
            const IntrusivePtr<IGpuDepthTexture> map = device->CreateDepthTexture(kMapSize, kMapSize);
            const IntrusivePtr<Mesh> occluder = TopLeftOccluder(*device);

            const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
                depthPainter.Paint(*map, *occluder);
                receiver.Paint(*map);
            });
            ExpectTopLeftShadow(image);
            // The two pixels at the right edge of the occluder: of the 3 x 3 texels around each, one and two columns are open
            ExpectPixel(image, 31, 24, Shade(1.0f / 3.0f));
            ExpectPixel(image, 32, 24, Shade(2.0f / 3.0f));

            // Beyond the far side of the light's volume nothing is in shadow, whatever the map holds
            receiver.constants.lightViewProjection = Mat4::Translation(Vec3{0.0f, 0.0f, 0.6f}) * receiver.constants.lightViewProjection;
            const PixelBuffer beyond = CaptureFrame(backend, kBackground, [&] { receiver.Paint(*map); });
            ExpectPixel(beyond, 24, 24, Shade(kLit));
            ExpectPixel(beyond, 40, 40, Shade(kLit));
        });
    }

    TEST(VulkanGpuShadowPixelTest, TheBiasGrowsWhereTheLightMeetsTheSurfaceAtASlant) {
        ForEachOffscreenBackend(kSize, kSize, [](VulkanRendererBackend& backend) {
            IGpuDevice* device = backend.GetGpuDevice();
            ASSERT_NE(device, nullptr);
            const DepthPainter depthPainter(*device);
            Receiver receiver(backend, *device);
            const IntrusivePtr<IGpuDepthTexture> map = device->CreateDepthTexture(kMapSize, kMapSize);
            // Nearer to the light than the receiver by one and a half biases, over the whole map
            const IntrusivePtr<Mesh> justAbove = Mesh::Create(*device, QuadData(-1.0f, -1.0f, 1.0f, 1.0f, kReceiverDepth - 1.5f * kBias));
            constexpr float kGrazing = 0.4f;

            const PixelBuffer facing = CaptureFrame(backend, kBackground, [&] {
                depthPainter.Paint(*map, *justAbove);
                receiver.Paint(*map);
            });
            ExpectPixel(facing, kSize / 2, kSize / 2, Shade(kShadowed));

            receiver.SetLambert(kGrazing);
            const PixelBuffer slanted = CaptureFrame(backend, kBackground, [&] { receiver.Paint(*map); });
            ExpectPixel(slanted, kSize / 2, kSize / 2, Shade(kLit, kGrazing));
        });
    }

    TEST(VulkanGpuShadowPixelTest, ADepthTextureOfAColorPassIsSampledAndLoadedAgain) {
        ForEachOffscreenBackend(kSize, kSize, [](VulkanRendererBackend& backend) {
            IGpuDevice* device = backend.GetGpuDevice();
            ASSERT_NE(device, nullptr);
            const DepthPainter depthPainter(*device);
            Receiver receiver(backend, *device);
            // The size of the output, so a colour pass takes it
            const IntrusivePtr<IGpuDepthTexture> map = device->CreateDepthTexture(kSize, kSize);
            const IntrusivePtr<Mesh> topLeft = TopLeftOccluder(*device);
            const IntrusivePtr<Mesh> bottomRight = Mesh::Create(*device, QuadData(0.0f, -1.0f, 1.0f, 0.0f, kOccluderDepth));
            std::expected<IntrusivePtr<IGpuPipeline>, String> lit = device->CreatePipeline(Renderer3D::MakeLitPipelineDesc());
            ASSERT_TRUE(lit.has_value()) << lit.error().c_str();
            const FrameConstants frame{Mat4::Identity(), Vec4(0.0f, 0.0f, 1.0f, 0.0f), Vec4(0.0f, 0.0f, 0.0f, 1.0f), Vec4(1.0f, 1.0f, 1.0f, 1.0f)};
            const DrawConstants draw{Mat4::Identity(), Vec4(1.0f, 1.0f, 1.0f, 1.0f)};

            for (int round = 0; round < kFrames; ++round) {
                SCOPED_TRACE(::testing::Message() << "frame " << round);
                const PixelBuffer first = CaptureFrame(backend, kBackground, [&] {
                    PassDesc colored;
                    colored.depth = PassDepth{map.Get(), PassLoadOp::Clear, 1.0f};
                    device->BeginPass(colored);
                    device->SetPipeline(**lit);
                    device->SetConstants(ConstantsSlot::Frame, BytesOf(frame));
                    device->SetConstants(ConstantsSlot::Draw, BytesOf(draw));
                    device->SetTexture(0, *receiver.white);
                    device->SetVertexBuffer(topLeft->GetVertexBuffer());
                    device->SetIndexBuffer(topLeft->GetIndexBuffer(), Mesh::GetIndexType());
                    device->DrawIndexed(topLeft->IndexCount(), 0, 0);
                    device->EndPass();
                    receiver.Paint(*map);
                });
                ExpectTopLeftShadow(first);
                // What the frame before sampled is loaded, added to and sampled again
                const PixelBuffer second = CaptureFrame(backend, kBackground, [&] {
                    depthPainter.Paint(*map, *bottomRight, PassLoadOp::Load);
                    receiver.Paint(*map);
                });
                ExpectPixel(second, 24, 24, Shade(kShadowed));
                ExpectPixel(second, 40, 40, Shade(kShadowed));
                ExpectPixel(second, 40, 24, Shade(kLit));
            }
        });
    }

    TEST(VulkanGpuShadowPixelTest, AMapIsSampledOverManyFramesAndReplacedWhileTheyAreInFlight) {
        ForEachOffscreenBackend(kSize, kSize, [](VulkanRendererBackend& backend) {
            IGpuDevice* device = backend.GetGpuDevice();
            ASSERT_NE(device, nullptr);
            const DepthPainter depthPainter(*device);
            Receiver receiver(backend, *device);
            IntrusivePtr<IGpuDepthTexture> map = device->CreateDepthTexture(kMapSize, kMapSize);
            const IntrusivePtr<Mesh> occluder = TopLeftOccluder(*device);

            // Written once, then only sampled. Nothing waits for the GPU between these
            for (int frame = 0; frame < kFrames; ++frame) {
                backend.BeginFrame(kBackground);
                if (frame == 0) {
                    depthPainter.Paint(*map, *occluder);
                }
                receiver.Paint(*map);
                backend.Present();
            }
            ExpectPixel(CaptureFrame(backend, kBackground, [&] { receiver.Paint(*map); }), 24, 24, Shade(kShadowed));

            for (int frame = 0; frame < kFrames; ++frame) {
                backend.BeginFrame(kBackground);
                map = device->CreateDepthTexture(frame % 2 == 0 ? kSize : kMapSize, frame % 2 == 0 ? kSize : kMapSize);
                depthPainter.Paint(*map, *occluder);
                receiver.Paint(*map);
                backend.Present();
            }
            const PixelBuffer image = CaptureFrame(backend, kBackground, [&] { receiver.Paint(*map); });
            ExpectPixel(image, 24, 24, Shade(kShadowed));
            ExpectPixel(image, 40, 40, Shade(kLit));
        });
    }

    TEST(VulkanGpuShadowPixelTest, AMapNothingWroteOrTheAttachmentOfThePassIsNotSampled) {
        ForEachOffscreenBackend(kSize, kSize, [](VulkanRendererBackend& backend) {
            IGpuDevice* device = backend.GetGpuDevice();
            ASSERT_NE(device, nullptr);
            const DepthPainter depthPainter(*device);
            Receiver receiver(backend, *device);
            const IntrusivePtr<IGpuDepthTexture> unwritten = device->CreateDepthTexture(kMapSize, kMapSize);
            const IntrusivePtr<IGpuDepthTexture> map = device->CreateDepthTexture(kMapSize, kMapSize);
            const IntrusivePtr<Mesh> occluder = TopLeftOccluder(*device);

            // The draws are dropped: they have no texture in the slot of the map
            const PixelBuffer dropped = CaptureFrame(backend, kBackground, [&] {
                receiver.Paint(*unwritten);
                receiver.Paint(*receiver.screenDepth);
            });
            ExpectPixel(dropped, 24, 24, kBackground);
            ExpectPixel(dropped, 40, 40, kBackground);

            ExpectTopLeftShadow(CaptureFrame(backend, kBackground, [&] {
                depthPainter.Paint(*map, *occluder);
                receiver.Paint(*map);
            }));
        });
    }

}  // namespace BECore::Tests
