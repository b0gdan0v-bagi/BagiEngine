#pragma once

#include <BECore/Format/Format.h>
#include <BECore/Renderer/MipChain.h>
#include <BECore/Types/Types.h>
#include <algorithm>
#include <cstdint>
#include <expected>

namespace BECore {

    /// The widest or highest side of an `HdrImage` the engine takes: far above any device's limit, and small enough that a chain's texel
    /// count fits a `uint64_t` many times over
    constexpr uint32_t kMaxHdrImageSide = 16384;
    /// Components of a texel: red, green, blue, alpha, each a half float
    constexpr size_t kHdrImageComponents = 4;
    /// The bytes of a texel in memory and on the GPU
    constexpr uint64_t kHdrImageTexelBytes = kHdrImageComponents * sizeof(uint16_t);

    /**
     * @brief A picture of half floats for `IRenderer::CreateHdrTexture()`: RGBA16F, linear, never clamped
     *
     * The levels are packed one after another in `texels`, level 0 first, each row by row with row 0 on top. A level's side is half its
     * parent's, at least 1 (`HdrImageLevelSide()`); the renderer builds none, so what the caller gives is what the sampler blends.
     */
    struct HdrImage {
        uint32_t width = 0;
        uint32_t height = 0;
        uint32_t levelCount = 1;
        Span<const uint16_t> texels;  ///< `HdrImageTexelCount() * kHdrImageComponents` half floats; the caller keeps them alive
    };

    /// The side of level @p level of a chain whose level 0 has @p side texels: halved each level, never below 1
    [[nodiscard]] constexpr uint32_t HdrImageLevelSide(uint32_t side, uint32_t level) {
        return MipChain::LevelSide(side, level);
    }

    /// The most levels a chain of this size can have (level 0 down to 1 x 1); 0 for a side of 0
    [[nodiscard]] constexpr uint32_t HdrImageMaxLevels(uint32_t width, uint32_t height) {
        uint32_t levels = 0;
        for (uint32_t longest = std::max(width, height); longest != 0; longest >>= 1) {
            ++levels;
        }
        return levels;
    }

    /// The texels of a chain, all levels (a texel is `kHdrImageComponents` half floats). The sides are at most `kMaxHdrImageSide`
    [[nodiscard]] constexpr uint64_t HdrImageTexelCount(uint32_t width, uint32_t height, uint32_t levelCount) {
        uint64_t count = 0;
        for (uint32_t level = 0; level < levelCount; ++level) {
            count += static_cast<uint64_t>(HdrImageLevelSide(width, level)) * HdrImageLevelSide(height, level);
        }
        return count;
    }

    /// Whether @p image can be a texture: sides within 1 and `kMaxHdrImageSide`, 1 to `HdrImageMaxLevels()` levels and exactly the texels
    /// of the chain. The error is a line for a log
    [[nodiscard]] inline std::expected<void, String> ValidateHdrImage(const HdrImage& image) {
        if (image.width == 0 || image.height == 0 || image.width > kMaxHdrImageSide || image.height > kMaxHdrImageSide) {
            return std::unexpected(Format("the HDR image is {} x {}: a side must be 1 to {}", image.width, image.height, kMaxHdrImageSide));
        }
        const uint32_t maxLevels = HdrImageMaxLevels(image.width, image.height);
        if (image.levelCount == 0 || image.levelCount > maxLevels) {
            return std::unexpected(Format("the HDR image has {} levels: {} x {} allows 1 to {}", image.levelCount, image.width, image.height, maxLevels));
        }
        const uint64_t expected = HdrImageTexelCount(image.width, image.height, image.levelCount) * kHdrImageComponents;
        if (image.texels.size() != expected) {
            return std::unexpected(Format("the HDR image holds {} half floats, its {} levels of {} x {} need {}", image.texels.size(), image.levelCount, image.width, image.height, expected));
        }
        return {};
    }

}  // namespace BECore
