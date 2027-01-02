#pragma once

#include <BECore/Renderer/GeometryVertex.h>
#include <BECore/Renderer/TexelContent.h>
#include <BECore/Renderer/TextureMips.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /**
     * @brief The mip chain of a picture, built on the CPU for every backend: levels 1 and further of an RGBA8 level 0.
     *
     * Each level is a box filter of the one before over the source texels a texel covers, so an odd side drops no row or column. Data
     * (TexelContent::Data) is averaged as the bytes are, each channel alone. Colour has straight alpha and is averaged in linear light (the
     * bytes are sRGB) and weighted by alpha, the alpha as it is. A texel that comes out with alpha 0 takes
     * the colour of the neighbours that have alpha, so filtering straight alpha makes no fringe. Level 0 stays the caller's: it is neither
     * kept nor changed. The chain remembers what it was built for, and a backend makes the texture of it: levels taken ready are colour,
     * the cooked files they come from being so. The static functions are also what a backend without mipmaps of its own chooses a level with.
     */
    class MipChain {
    public:
        /// A texel is RGBA8, red first
        static constexpr size_t kTexelBytes = 4;

        /// The most levels of any chain, level 0 included: what a backend sizes its per level arrays by
        static constexpr uint32_t kMaxLevels = 32;

        /// The levels, level 0 included, that a picture of this size gets under @p mips: down to 1 x 1 or the limit, at least 1
        [[nodiscard]] static uint32_t CountLevels(uint32_t width, uint32_t height, TextureMips mips);

        /// A side of level @p level of a picture whose level 0 has @p side texels there
        [[nodiscard]] static constexpr uint32_t LevelSide(uint32_t side, uint32_t level) {
            const uint32_t shifted = level < kMaxLevels ? side >> level : 0;
            return shifted > 0 ? shifted : 1;
        }

        /// The bytes of the first @p levels levels of a picture of this size, level 0 included
        [[nodiscard]] static uint64_t ChainBytes(uint32_t width, uint32_t height, uint32_t levels);

        /// The level to draw from when an output pixel covers @p texelsPerPixel texels of level 0: the floor of its base-2 logarithm, so a
        /// picture shown at more than half its size stays on level 0. Within @p levelCount.
        [[nodiscard]] static uint32_t ChooseLevel(float texelsPerPixel, uint32_t levelCount);

        /// The texels of a @p textureWidth by @p textureHeight picture that one unit of position covers in a textured triangle: the larger of
        /// the two derivatives along the axes of the positions, so a squashed picture counts its squashed axis. Pass positions in output
        /// pixels, or divide the result by the scale to them. A triangle without area gives 0.
        [[nodiscard]] static float TexelsPerPixel(const GeometryVertex& a, const GeometryVertex& b, const GeometryVertex& c, float textureWidth, float textureHeight);

        /// What ChooseLevel(TexelsPerPixel(a, b, c, textureWidth, textureHeight), levelCount) gives, but a triangle that is clearly on level 0
        /// is found without the square roots, and a picture of one level without any arithmetic: the choice of a backend that draws a
        /// triangle at a time.
        [[nodiscard]] static uint32_t ChooseTriangleLevel(const GeometryVertex& a, const GeometryVertex& b, const GeometryVertex& c, float textureWidth, float textureHeight, uint32_t levelCount);

        /// Builds the levels @p mips allows from @p rgba, which holds `width * height * kTexelBytes` bytes, rows from the top
        MipChain(const uint8_t* rgba, uint32_t width, uint32_t height, TextureMips mips, TexelContent content = TexelContent::Color);

        /// Takes levels that are built already: @p levels holds levels 1 to @p levelCount - 1, packed as GetPixels() gives them
        MipChain(uint32_t width, uint32_t height, uint32_t levelCount, Vector<uint8_t> levels);

        /// What the levels were averaged as, and so what the texture of this chain is sampled as
        [[nodiscard]] TexelContent GetContent() const {
            return _content;
        }

        /// Level 0 included
        [[nodiscard]] uint32_t GetLevelCount() const {
            return _levelCount;
        }

        [[nodiscard]] uint32_t GetWidth(uint32_t level) const {
            return LevelSide(_width, level);
        }

        [[nodiscard]] uint32_t GetHeight(uint32_t level) const {
            return LevelSide(_height, level);
        }

        /// Levels 1 and further, packed one after another: what one staging copy takes
        [[nodiscard]] Span<const uint8_t> GetPixels() const {
            return {_pixels.data(), _pixels.size()};
        }

        /// The pixels of level @p level, from 1 to GetLevelCount() - 1
        [[nodiscard]] Span<const uint8_t> GetLevel(uint32_t level) const;

    private:
        uint32_t _width = 0;
        uint32_t _height = 0;
        uint32_t _levelCount = 1;
        TexelContent _content = TexelContent::Color;
        Vector<uint8_t> _pixels;
    };

}  // namespace BECore
