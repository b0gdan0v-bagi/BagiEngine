#pragma once

#include <BECore/Renderer/BlockImage.h>
#include <BECore/Renderer/TextureMips.h>
#include <BECore/Types/Types.h>
#include <CoreSDL/ImageFile.h>
#include <cstddef>
#include <cstdint>
#include <expected>

/**
 * A cooked texture: one KTX2 file (UASTC LDR 4x4 with Zstandard, sRGB, straight alpha, its mip chain) beside the picture it was made from.
 * The format and who writes it: src/Modules/TextureCook/CLAUDE.md. CookedTexture.cpp is the one place of a game that includes the transcoder.
 */
namespace BECore {

    /// A part of the source key: raise it when the cook changes what it writes, and every cooked file is stale. That includes the committed
    /// `.ktx2` of tests/WebGl/CookedSample, which no desktop test reads: cook them again (`BagiTextureCook tests/WebGl/CookedSample`)
    inline constexpr uint32_t kTextureCookVersion = 1;

    /// The KTX2 keys of a cooked file: what it was made from, and the digest of the file
    inline constexpr StringView kCookedSourceKeyName = "BagiSource";
    inline constexpr StringView kCookedDigestKeyName = "BagiDigest";

    /// The characters of the digest value: the writer reserves as many, any text, for SealCookedTexture()
    inline constexpr size_t kCookedDigestLength = 64;

    /// Sets up the tables of the transcoder, once. Any thread
    void EnsureTranscoderInit();

    /// The path of the cooked file of the picture at @p picturePath: `.ktx2` after the whole name, so `a.png` and `a.jpg` do not share one
    [[nodiscard]] String CookedTexturePath(StringView picturePath);

    /// The source key of a picture whose file holds @p source, cooked with the levels @p mips allows. A cooked file is current only while
    /// its own key is this text
    [[nodiscard]] String CookedSourceKey(Span<const uint8_t> source, TextureMips mips);

    /// Whether @p file is a KTX2 file with the source key of the cook, whole or damaged: what the cook may write over or remove
    [[nodiscard]] bool HasCookedSourceKey(Span<const uint8_t> file);

    /// The last step of the writer: the digest of @p file goes into the value of its kCookedDigestKeyName key
    [[nodiscard]] std::expected<void, String> SealCookedTexture(Span<uint8_t> file);

    /// RGBA8 levels read from a cooked file
    struct CookedRgba {
        RgbaImage image;            ///< level 0
        uint32_t levelCount = 1;    ///< level 0 included
        Vector<uint8_t> mipPixels;  ///< levels 1 and further, packed as MipChain::GetPixels() has them
    };

    /**
     * @brief The bytes of a cooked file, checked whole. Its methods change nothing, so any thread may read
     *
     * Open() refuses a file without the engine's keys and one whose digest does not match, so the transcoder only ever gets bytes the writer
     * made: it asserts on some damaged blocks. The digest is no signature; a cooked file is content of the game, not input of a peer.
     */
    class CookedTexture {
    public:
        /// Takes the bytes of a file. The error is a line for a log
        [[nodiscard]] static std::expected<CookedTexture, String> Open(Vector<uint8_t> file);

        /// Of level 0, in texels
        [[nodiscard]] uint32_t GetWidth() const {
            return _width;
        }

        [[nodiscard]] uint32_t GetHeight() const {
            return _height;
        }

        /// The levels the file holds, level 0 included
        [[nodiscard]] uint32_t GetLevelCount() const {
            return _levelCount;
        }

        /// The source key the writer stored
        [[nodiscard]] StringView GetSourceKey() const {
            return {_sourceKey.data(), _sourceKey.size()};
        }

        /// The levels @p mips allows, as far as the file has them, transcoded to @p format
        [[nodiscard]] std::expected<BlockImage, String> ReadBlocks(TextureBlockFormat format, TextureMips mips) const;

        /// The levels @p mips allows, as far as the file has them, as RGBA8
        [[nodiscard]] std::expected<CookedRgba, String> ReadRgba(TextureMips mips) const;

    private:
        CookedTexture() = default;

        Vector<uint8_t> _file;
        String _sourceKey;
        uint32_t _width = 0;
        uint32_t _height = 0;
        uint32_t _levelCount = 0;
        bool _hasAlpha = false;
    };

}  // namespace BECore
