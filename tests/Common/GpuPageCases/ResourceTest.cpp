#include <BECore/Renderer/MipChain.h>
#include <Common/GpuPageCases/GpuPageTestBackend.h>

// What a texture holds, which only a page can read back

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kSide = 32;
        const Color kRed{255, 0, 0, 255};
        const Color kGreen{0, 200, 40, 255};

    }  // namespace

    TEST(BE_GPU_SUITE(ResourceTest), ATextureAndItsLevelsKeepTheirPixels) {
        GpuBackend::ForEach(kSide, kSide, [](IRenderer& renderer) {
            constexpr uint32_t kWidth = 6;
            constexpr uint32_t kHeight = 4;
            // The upper half red, the lower green: a turned upload shows
            Vector<uint8_t> pixels;
            for (uint32_t pixel = 0; pixel < kWidth * kHeight; ++pixel) {
                const Color& colour = pixel < kWidth * kHeight / 2 ? kRed : kGreen;
                pixels.insert(pixels.end(), {colour.r, colour.g, colour.b, colour.a});
            }
            const IntrusivePtr<ITexture> full = renderer.CreateTexture(pixels.data(), kWidth, kHeight);
            ASSERT_TRUE(full);
            const PixelBuffer first = GpuBackend::ReadTextureLevel(renderer, *full, 0);
            ExpectPixel(first, 0, 0, kRed);
            ExpectPixel(first, kWidth - 1, kHeight - 1, kGreen);
            const MipChain chain(pixels.data(), kWidth, kHeight, TextureMips::Full());
            const uint8_t* smallest = chain.GetLevel(2).data();
            ExpectPixel(GpuBackend::ReadTextureLevel(renderer, *full, 2), 0, 0, Color{smallest[0], smallest[1], smallest[2], smallest[3]});
        });
    }

    // The bytes of a data texture are numbers: its levels are their plain average, which an average in linear light is not
    TEST(BE_GPU_SUITE(ResourceTest), ADataTextureAveragesItsBytesAsTheyAre) {
        GpuBackend::ForEach(kSide, kSide, [](IRenderer& renderer) {
            const Array<uint8_t, 8> pixels{0, 0, 0, 255, 200, 100, 60, 255};
            const IntrusivePtr<ITexture> data = renderer.CreateDataTexture(pixels.data(), 2, 1);
            ASSERT_TRUE(data);
            EXPECT_EQ(data->GetMipLevelCount(), 2u);
            ExpectPixel(GpuBackend::ReadTextureLevel(renderer, *data, 1), 0, 0, Color{100, 50, 30, 255});
        });
    }

}  // namespace BECore::Tests
