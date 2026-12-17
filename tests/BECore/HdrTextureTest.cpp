#include <BECore/Renderer/Environment/HalfFloat.h>
#include <BECore/Renderer/HdrImage.h>
#include <BECore/Renderer/ITexture.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        // 4 x 2 texels and a level of 2 x 1, four half floats each
        constexpr uint32_t kWidth = 4;
        constexpr uint32_t kHeight = 2;
        constexpr uint32_t kTexelsOfBothLevels = 4 * 2 + 2 * 1;

        Vector<uint16_t> MakeTexels() {
            Vector<uint16_t> texels;
            for (uint32_t i = 0; i < kTexelsOfBothLevels * kHdrImageComponents; ++i) {
                texels.push_back(FloatToHalf(static_cast<float>(i) * 0.5f));
            }
            return texels;
        }

    }  // namespace

    TEST(HdrTextureTest, TheRecordingRendererKeepsTheLevelsAndCountsEightBytesATexel) {
        RecordingRenderer renderer;
        const Vector<uint16_t> texels = MakeTexels();
        renderer.TakeRenderCounters();

        const IntrusivePtr<ITexture> texture = renderer.CreateHdrTexture({kWidth, kHeight, 2, texels});

        ASSERT_TRUE(texture);
        EXPECT_EQ(texture->GetMipLevelCount(), 2u);
        EXPECT_EQ(texture->GetWidth(), static_cast<float>(kWidth));
        EXPECT_EQ(texture->GetHeight(), static_cast<float>(kHeight));
        EXPECT_EQ(texture->GetPath(), TexturePaths::memory);
        const auto* recorded = dynamic_cast<const RecordedHdrTexture*>(texture.Get());
        ASSERT_NE(recorded, nullptr);
        EXPECT_EQ(recorded->GetTexels(), texels);
        EXPECT_EQ(renderer.TakeRenderCounters().textureUploadBytes, kTexelsOfBothLevels * kHdrImageTexelBytes);
    }

    TEST(HdrTextureTest, AnImageThatFailsValidationMakesNoTextureAndCountsNothing) {
        RecordingRenderer renderer;
        const Vector<uint16_t> texels = MakeTexels();
        renderer.TakeRenderCounters();

        EXPECT_FALSE(renderer.CreateHdrTexture({kWidth, kHeight, 2, Span<const uint16_t>(texels.data(), texels.size() - 1)}));
        EXPECT_FALSE(renderer.CreateHdrTexture({kWidth, kHeight, 0, texels}));
        EXPECT_FALSE(renderer.CreateHdrTexture({kWidth, 0, 1, texels}));

        EXPECT_EQ(renderer.texturesCreated, 0u);
        EXPECT_EQ(renderer.TakeRenderCounters().textureUploadBytes, 0u);
    }

}  // namespace BECore::Tests
