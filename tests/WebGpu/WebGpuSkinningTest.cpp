#include <Common/GpuSkinningCases.h>
#include <WebGpu/WebGpuTestSupport.h>

// Skinning on the WebGPU backend, whose joint matrices come through a storage buffer: the pictures of the other GPU backends

namespace BECore::Tests {

    using namespace GpuPass;

    namespace {

        void WithPassBackend(FunctionRef<void(WebGpuRendererBackend& backend)> body) {
            WithWebGpuBackend(kWidth, kHeight, body);
        }

    }  // namespace

    TEST(WebGpuSkinningTest, SkinnedVerticesFollowTheirJoints) {
        WithPassBackend([](WebGpuRendererBackend& backend) { ExpectSkinnedVerticesToFollowTheirJoints(backend); });
    }

    TEST(WebGpuSkinningTest, InstancesOfOneDrawTakeTheirOwnJoints) {
        WithPassBackend([](WebGpuRendererBackend& backend) { ExpectInstancesOfOneDrawToTakeTheirOwnJoints(backend); });
    }

    TEST(WebGpuSkinningTest, EveryDrawReadsTheStorageBoundAtIt) {
        WithPassBackend([](WebGpuRendererBackend& backend) { ExpectEveryDrawToReadTheStorageBoundAtIt(backend); });
    }

    TEST(WebGpuSkinningTest, ASkinnedMeshCastsAndReceivesTheShadowOfItsPose) {
        WithPassBackend([](WebGpuRendererBackend& backend) { ExpectASkinnedMeshToCastAndReceiveTheShadowOfItsPose(backend); });
    }

    TEST(WebGpuSkinningTest, TheSampleModelIsDrawnInItsPose) {
        // Preloaded by CMakeLists.txt
        WithPassBackend([](WebGpuRendererBackend& backend) { ExpectTheSampleModelToBeDrawnInItsPose(backend, Path("/model/sample_rig.glb")); });
    }

    // The palette grows past the first buffer of the storage blocks, so a second one and a binding of another size take it
    TEST(WebGpuSkinningTest, APaletteLongerThanAStorageBufferSkinsAsAShortOne) {
        WithPassBackend([](WebGpuRendererBackend& backend) {
            const SkinningPainter painter(backend);
            ASSERT_TRUE(painter.pipeline);
            const auto& device = static_cast<const WebGpuDevice&>(*painter.device);
            constexpr uint32_t kLongPalette = 8192;  // twice what a page of the ring holds

            const auto to = [](float x, float y) { return Mat4::Translation(Vec3{x, y, 0.0f}); };
            // A piece that takes any other matrix than the two below leaves the picture
            Vector<Mat4> palette(kLongPalette, to(0.0f, 4.0f));
            palette.front() = to(-0.5f, 0.5f);
            palette.back() = to(0.0f, -0.5f);
            SkinnedQuads pieces;
            pieces.Add({0.0f, 0.0f}, {0.1f, 0.1f}, {0, 0, 0, 0}, {1.0f, 0.0f, 0.0f, 0.0f});
            const Vector<InstanceData> instances{SkinnedInstance(Mat4::Translation(Vec3{0.0f, 0.0f, 0.5f})), SkinnedInstance(Mat4::Translation(Vec3{0.0f, 0.0f, 0.5f}), kLongPalette - 1)};
            const Vec3 front{0.0f, 0.0f, 1.0f};

            uint64_t warmedUp = 0;
            for (uint32_t frame = 0; frame < kWebGpuFramesInFlight * 2; ++frame) {
                SCOPED_TRACE(::testing::Message() << "frame " << frame);
                const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
                    const GpuFrameStorage small = painter.AddPalette({to(0.0f, 0.0f)});
                    EXPECT_FALSE(small.Empty());
                    const GpuFrameStorage joints = painter.AddPalette(palette);
                    painter.Begin();
                    painter.LightFrom(front);
                    painter.device->SetFrameStorage(joints);
                    painter.Draw(pieces, instances);
                    painter.device->EndPass();
                });

                const Color lit = ShadeOf(front, front);
                ExpectAt(image, -0.5f, 0.5f, lit);
                ExpectAt(image, 0.0f, -0.5f, lit);
                ExpectAt(image, 0.0f, 0.0f, kBackground);
                if (frame == 0) {
                    warmedUp = device.GetFrameStorageCapacity();
                }
            }
            EXPECT_EQ(device.GetFrameStorageCapacity(), warmedUp) << "a steady frame makes no memory";
        });
    }

}  // namespace BECore::Tests
