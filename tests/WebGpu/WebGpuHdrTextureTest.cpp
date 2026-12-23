#include <Common/GpuEnvironmentCases.h>
#include <CoreWebGpu/WebGpuTexture.h>
#include <WebGpu/WebGpuTestSupport.h>
#include <cstring>

namespace BECore::Tests {

    TEST(WebGpuHdrTextureTest, AHalfFloatTextureKeepsTheValuesOfEveryLevelAndItsRowOrder) {
        WithWebGpuBackend(GpuPass::kWidth, GpuPass::kHeight, [](WebGpuRendererBackend& backend) {
            using namespace GpuEnvironment;
            const Vector<uint16_t> texels = MakeHdrTexels();
            backend.TakeRenderCounters();
            const IntrusivePtr<ITexture> texture = backend.CreateHdrTexture({kHdrWidth, kHdrHeight, kHdrLevels, texels});
            ASSERT_TRUE(texture);
            EXPECT_EQ(texture->GetState(), ResourceState::Loaded);
            EXPECT_EQ(texture->GetPath(), TexturePaths::memory);
            EXPECT_EQ(texture->GetWidth(), static_cast<float>(kHdrWidth));
            EXPECT_EQ(texture->GetHeight(), static_cast<float>(kHdrHeight));
            EXPECT_EQ(texture->GetMipLevelCount(), kHdrLevels);
            EXPECT_EQ(backend.TakeRenderCounters().textureUploadBytes, texels.size() * sizeof(uint16_t));

            size_t offset = 0;  // in half floats
            for (uint32_t level = 0; level < kHdrLevels; ++level) {
                SCOPED_TRACE(level);
                const uint32_t width = HdrImageLevelSide(kHdrWidth, level);
                const uint32_t height = HdrImageLevelSide(kHdrHeight, level);
                const Vector<uint8_t> stored =
                    ReadWebGpuLevel(backend, static_cast<const WebGpuTexture&>(*texture).GetTexture(), level, width * static_cast<uint32_t>(kHdrImageTexelBytes), height, {width, height, 1});
                const size_t values = static_cast<size_t>(width) * height * kHdrImageComponents;
                ASSERT_EQ(stored.size(), values * sizeof(uint16_t));
                EXPECT_EQ(std::memcmp(stored.data(), texels.data() + offset, stored.size()), 0);
                offset += values;
            }
        });
    }

    TEST(WebGpuHdrTextureTest, AHalfFloatTextureKeepsItsValuesAndDrawsAsGiven) {
        WithWebGpuBackend(GpuPass::kWidth, GpuPass::kHeight, [](WebGpuRendererBackend& backend) { GpuEnvironment::ExpectAHdrTextureToKeepItsValuesAndDrawAsGiven(backend); });
    }

    TEST(WebGpuHdrTextureTest, AnImageThatCannotBeATextureMakesNone) {
        WithWebGpuBackend(GpuPass::kWidth, GpuPass::kHeight, [](WebGpuRendererBackend& backend) { GpuEnvironment::ExpectABadHdrImageToBeRefused(backend); });
    }

}  // namespace BECore::Tests
