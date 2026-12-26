#pragma once

#include <BECore/Renderer/Environment/EnvironmentData.h>
#include <BECore/Renderer/HdrImage.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /// Two skies to blend between, as one texture: every level holds the rows of the first sky and then those of the second
    struct EnvironmentPair {
        uint32_t width = 0;   ///< of level 0, that of each sky
        uint32_t height = 0;  ///< of level 0: twice that of each sky
        uint32_t levelCount = 0;
        Vector<uint16_t> texels;  ///< RGBA half floats of an `HdrImage`, level 0 first

        /// The texels as the image `IRenderer::CreateHdrTexture()` takes; it views `texels`
        [[nodiscard]] HdrImage AsHdrImage() const {
            return {width, height, levelCount, {texels.data(), texels.size()}};
        }
    };

    /// Whether the two can be one pair texture: both valid, of one size and level count, with a height that every level halves without a rest
    /// (else a level of the pair would not be twice as high as the sky's). The error names both sizes and what to do
    [[nodiscard]] std::expected<void, String> CheckEnvironmentPair(const EnvironmentData& first, const EnvironmentData& second);

    /// The pair of the two, or the error of CheckEnvironmentPair()
    [[nodiscard]] std::expected<EnvironmentPair, String> MakeEnvironmentPair(const EnvironmentData& first, const EnvironmentData& second);

}  // namespace BECore
