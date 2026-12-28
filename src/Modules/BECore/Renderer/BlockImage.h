#pragma once

#include <BECore/Assert/AssertMacros.h>
#include <BECore/Format/Format.h>
#include <BECore/Renderer/MipChain.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/FunctionRef.h>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace BECore {

    /// A GPU block format that a cooked texture is transcoded to, in the order of preference (ASTC 4x4 loses nothing of the cooked file). Every
    /// one of them holds 4 x 4 texels in 16 bytes
    CORE_ENUM(TextureBlockFormat, uint8_t,
              Astc4x4,    ///< ASTC LDR 4x4
              Bc7,        ///< BC7
              Etc2Rgba8)  ///< an ETC2 colour block and an EAC alpha block

    /// The levels of a picture as blocks of one format: level 0 first, one after another, the rows of blocks from the top
    struct BlockImage {
        static constexpr uint32_t kBlockSide = 4;
        static constexpr size_t kBlockBytes = 16;
        /// A block takes the bytes of this many RGBA8 texels, the unit IRenderer::CountTextureUpload() counts in
        static constexpr uint32_t kRgbaTexelsPerBlock = kBlockBytes / MipChain::kTexelBytes;

        /// The blocks along a side of @p side texels: a last block that is partly outside the picture counts whole
        [[nodiscard]] static constexpr uint32_t BlocksAlong(uint32_t side) {
            return (side + kBlockSide - 1) / kBlockSide;
        }

        /// Counts on @p renderer (IRenderer::CountTextureUpload) the upload of a level of blocks that is @p width by @p height texels
        template <typename TRenderer>
        static void CountLevelUpload(TRenderer& renderer, uint32_t width, uint32_t height) {
            renderer.CountTextureUpload(BlocksAlong(width) * kRgbaTexelsPerBlock, BlocksAlong(height));
        }

        /// The bytes of level @p level of a picture whose level 0 is @p width by @p height texels
        [[nodiscard]] static constexpr size_t LevelBytes(uint32_t width, uint32_t height, uint32_t level) {
            return static_cast<size_t>(BlocksAlong(MipChain::LevelSide(width, level))) * BlocksAlong(MipChain::LevelSide(height, level)) * kBlockBytes;
        }

        /// The bytes of the first @p levels levels
        [[nodiscard]] static constexpr size_t ChainBytes(uint32_t width, uint32_t height, uint32_t levels) {
            size_t bytes = 0;
            for (uint32_t level = 0; level < levels; ++level) {
                bytes += LevelBytes(width, height, level);
            }
            return bytes;
        }

        /// The blocks of level @p level, below levelCount
        [[nodiscard]] Span<const uint8_t> GetLevel(uint32_t level) const {
            ASSERT(level < levelCount);
            return Span<const uint8_t>{blocks.data(), blocks.size()}.subspan(ChainBytes(width, height, level), LevelBytes(width, height, level));
        }

        TextureBlockFormat format = TextureBlockFormat::Astc4x4;
        uint32_t width = 0;  ///< of level 0, in texels
        uint32_t height = 0;
        uint32_t levelCount = 0;
        Vector<uint8_t> blocks;
    };

    /// Whether @p image can be a texture: sides of whole blocks above 0, from 1 level to the full chain of its size, and exactly the bytes of
    /// its levels, so an upload reads no further. A device's limit is not looked at (ValidateTexturePixels()). The error is a line for a log
    [[nodiscard]] inline std::expected<void, String> ValidateBlockImage(const BlockImage& image) {
        const bool wholeBlocks = image.width != 0 && image.height != 0 && image.width % BlockImage::kBlockSide == 0 && image.height % BlockImage::kBlockSide == 0;
        if (!wholeBlocks || image.levelCount == 0 || image.levelCount > MipChain::CountLevels(image.width, image.height, TextureMips::Full()) ||
            image.blocks.size() != BlockImage::ChainBytes(image.width, image.height, image.levelCount)) {
            return std::unexpected(Format("no block texture of {} x {} with {} levels can be made of {} bytes", image.width, image.height, image.levelCount, image.blocks.size()));
        }
        return {};
    }

    /// The format a backend asks its cooked textures in: the first one it @p samples. None: it takes them as RGBA8
    [[nodiscard]] inline Optional<TextureBlockFormat> PickBlockFormat(FunctionRef<bool(TextureBlockFormat)> samples) {
        for (const TextureBlockFormat format : EnumUtils<TextureBlockFormat>::Values()) {
            if (samples(format)) {
                return format;
            }
        }
        return std::nullopt;
    }

}  // namespace BECore
