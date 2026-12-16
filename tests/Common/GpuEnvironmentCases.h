#pragma once

// The cases of the environment light and of the fog on a GPU backend. The tests of the GPU backends call them, so they expect the same pixels
// of each; every case takes a started backend with a back buffer of GpuPass::kWidth x kHeight.

#include <BECore/Math/Color.h>
#include <BECore/Renderer/Environment/HalfFloat.h>
#include <BECore/Renderer/HdrImage.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Types/Types.h>
#include <Common/FrameCapture.h>
#include <Common/GpuPassCases.h>
#include <cstddef>
#include <cstdint>
#include <gtest/gtest.h>

namespace BECore::Tests::GpuEnvironment {

    using GpuPass::Encode;
    using GpuPass::kBackground;
    using GpuPass::kHeight;
    using GpuPass::kWidth;

    // The picture of the case of the half-float texture: two levels, level 1 half the width and height
    inline constexpr uint32_t kHdrWidth = 4;
    inline constexpr uint32_t kHdrHeight = 2;
    inline constexpr uint32_t kHdrLevels = 2;
    inline constexpr float kHdrLevelOneValue = 0.25f;
    // Where it is drawn: 1:1, so a sample is the centre of a texel and level 0 is the one the sampler takes
    inline constexpr float kHdrX = 8.0f;
    inline constexpr float kHdrY = 8.0f;
    // A tint of a light grey: its linear value is 0.125 within a byte's rounding, so the largest texel, 8.0, reaches 1.0 and a clamped upload gives 0.125
    inline const Color kHdrTint{99, 99, 99, 255};

    /// The value of a channel of the texel at @p index: distinct across the eight texels, one above 1, each of them a whole number of eighths
    /// so that a half float holds it exactly
    inline float HdrChannelValue(uint32_t index) {
        constexpr Array<float, 8> kValues{0.0f, 0.5f, 1.0f, 2.0f, 3.0f, 4.0f, 6.0f, 8.0f};
        return kValues[index % kValues.size()];
    }

    /// The half floats of the two levels, in the layout of HdrImage: level 0 row by row from the top, then level 1. Red, green and blue
    /// follow the texel index at other offsets, so a swapped channel or a turned row shows
    inline Vector<uint16_t> MakeHdrTexels() {
        Vector<uint16_t> texels;
        for (uint32_t texel = 0; texel < kHdrWidth * kHdrHeight; ++texel) {
            texels.push_back(FloatToHalf(HdrChannelValue(texel)));
            texels.push_back(FloatToHalf(HdrChannelValue(texel + 3)));
            texels.push_back(FloatToHalf(HdrChannelValue(texel + 5)));
            texels.push_back(FloatToHalf(1.0f));
        }
        for (uint32_t texel = 0; texel < HdrImageLevelSide(kHdrWidth, 1) * HdrImageLevelSide(kHdrHeight, 1); ++texel) {
            texels.insert(texels.end(), {FloatToHalf(kHdrLevelOneValue), FloatToHalf(kHdrLevelOneValue), FloatToHalf(kHdrLevelOneValue), FloatToHalf(1.0f)});
        }
        return texels;
    }

    /// What a texel channel of @p value makes of the tinted draw in the 8-bit output: the sampler hands the shader the value as it is, the tint
    /// multiplies it in linear light and the target encodes it
    inline uint8_t ExpectedHdrChannel(float value) {
        return Encode(value * SrgbToLinear(kHdrTint.r));
    }

    /**
     * An RGBA16F texture keeps what it was given: a value above 1 (8.0 would show as 0.125 if the upload clamped it), the row order, the
     * channels and the levels, and the renderer counts its bytes. The pixels are those of a 1:1 draw of level 0 with a tint, since the output
     * is 8-bit: the texel times the tint, encoded.
     */
    inline void ExpectAHdrTextureToKeepItsValuesAndDrawAsGiven(IRenderer& backend) {
        const Vector<uint16_t> texels = MakeHdrTexels();
        const HdrImage image{kHdrWidth, kHdrHeight, kHdrLevels, texels};
        ASSERT_TRUE(ValidateHdrImage(image).has_value());

        backend.TakeRenderCounters();
        const IntrusivePtr<ITexture> texture = backend.CreateHdrTexture(image);
        ASSERT_TRUE(texture);
        EXPECT_EQ(texture->GetState(), ResourceState::Loaded);
        EXPECT_EQ(texture->GetPath(), TexturePaths::memory);
        EXPECT_EQ(texture->GetWidth(), static_cast<float>(kHdrWidth));
        EXPECT_EQ(texture->GetHeight(), static_cast<float>(kHdrHeight));
        EXPECT_EQ(texture->GetMipLevelCount(), kHdrLevels);
        EXPECT_EQ(backend.TakeRenderCounters().textureUploadBytes, texels.size() * sizeof(uint16_t));

        const PixelBuffer frame =
            CaptureFrame(backend, kBackground, [&] { backend.DrawTexture(*texture, nullptr, kHdrX, kHdrY, static_cast<float>(kHdrWidth), static_cast<float>(kHdrHeight), kHdrTint); });
        for (uint32_t row = 0; row < kHdrHeight; ++row) {
            for (uint32_t column = 0; column < kHdrWidth; ++column) {
                SCOPED_TRACE(::testing::Message() << "texel " << column << ", " << row);
                const uint32_t texel = row * kHdrWidth + column;
                ExpectPixel(frame, static_cast<uint32_t>(kHdrX) + column, static_cast<uint32_t>(kHdrY) + row,
                            {ExpectedHdrChannel(HdrChannelValue(texel)), ExpectedHdrChannel(HdrChannelValue(texel + 3)), ExpectedHdrChannel(HdrChannelValue(texel + 5)), 255});
            }
        }
        ExpectPixel(frame, 2, 2, kBackground);
        backend.WaitIdle();  // before the texture goes
    }

    /// A picture that cannot be a texture makes none, and the renderer is left as it was
    inline void ExpectABadHdrImageToBeRefused(IRenderer& backend) {
        const Vector<uint16_t> texels = MakeHdrTexels();
        backend.TakeRenderCounters();
        EXPECT_FALSE(backend.CreateHdrTexture({kHdrWidth, kHdrHeight, kHdrLevels, Span<const uint16_t>(texels.data(), texels.size() - 1)}));
        EXPECT_FALSE(backend.CreateHdrTexture({kHdrWidth, kHdrHeight, 0, texels}));
        EXPECT_FALSE(backend.CreateHdrTexture({0, kHdrHeight, 1, texels}));
        EXPECT_FALSE(backend.CreateHdrTexture({kHdrWidth, kHdrHeight, 4, texels}));
        EXPECT_EQ(backend.TakeRenderCounters().textureUploadBytes, 0u);
    }

}  // namespace BECore::Tests::GpuEnvironment
