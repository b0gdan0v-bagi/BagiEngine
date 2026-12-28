#include <Common/GpuSkinningCases.h>
#include <CoreWebGl/WebGlShaderTable.h>
#include <WebGl/WebGlTestSupport.h>

// What the WebGL backend alone has of skinning, whose joint matrices come through a texture; the shared cases are in
// Common/GpuCases/SkinningTest.cpp

namespace BECore::Tests {

    using namespace GpuPass;

    // Short blocks come first, so the textures that held them are replaced by taller ones
    TEST(WebGlSkinningTest, APaletteLongerThanARowOfTheStorageTextureSkinsAsAShortOne) {
        WithWebGlBackend(kWidth, kHeight, [](WebGlRendererBackend& backend) {
            const SkinningPainter painter(backend);
            ASSERT_TRUE(painter.pipeline);
            const auto& device = static_cast<const WebGlDevice&>(*painter.device);
            constexpr uint32_t kRowJoints = kWebGlStorageRowTexels / 4;  // a matrix is four texels

            const auto to = [](float x, float y) { return Mat4::Translation(Vec3{x, y, 0.0f}); };
            // Two rows and a part of a third. A piece that takes any other matrix than the three below leaves the picture
            Vector<Mat4> palette(2 * kRowJoints + 8, to(0.0f, 4.0f));
            palette[kRowJoints - 1] = to(-0.5f, 0.5f);
            palette[kRowJoints] = to(0.5f, 0.5f);
            palette.back() = to(0.0f, -0.5f);
            SkinnedQuads pieces;
            pieces.Add({0.0f, 0.0f}, {0.1f, 0.1f}, {0, 0, 0, 0}, {1.0f, 0.0f, 0.0f, 0.0f}).Add({0.0f, 0.0f}, {0.1f, 0.1f}, {1, 0, 0, 0}, {1.0f, 0.0f, 0.0f, 0.0f});
            const Vector<InstanceData> instances{SkinnedInstance(Mat4::Translation(Vec3{0.0f, 0.0f, 0.5f}), kRowJoints - 1),
                                                 SkinnedInstance(Mat4::Translation(Vec3{0.0f, 0.0f, 0.5f}), static_cast<uint32_t>(palette.size()) - 2)};
            const Vec3 front{0.0f, 0.0f, 1.0f};

            for (uint32_t frame = 0; frame < kWebGlFramesInFlight; ++frame) {
                backend.BeginFrame(kBackground);
                EXPECT_FALSE(painter.AddPalette({to(0.0f, 0.0f)}).Empty());
                backend.Present();
            }
            uint64_t warmedUp = 0;
            for (uint32_t frame = 0; frame < kWebGlFramesInFlight * 2; ++frame) {
                SCOPED_TRACE(::testing::Message() << "frame " << frame);
                const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
                    const GpuFrameStorage joints = painter.AddPalette(palette);
                    painter.Begin();
                    painter.LightFrom(front);
                    painter.device->SetFrameStorage(joints);
                    painter.Draw(pieces, instances);
                    painter.device->EndPass();
                });

                const Color lit = ShadeOf(front, front);
                ExpectAt(image, -0.5f, 0.5f, lit);
                ExpectAt(image, 0.5f, 0.5f, lit);
                ExpectAt(image, 0.0f, -0.5f, lit);
                ExpectAt(image, 0.0f, 0.0f, kBackground);
                if (frame + 1 == kWebGlFramesInFlight) {
                    warmedUp = device.GetFrameStorageCapacity();
                }
            }
            EXPECT_EQ(device.GetFrameStorageCapacity(), warmedUp) << "a steady frame makes no memory";
        });
    }

}  // namespace BECore::Tests
