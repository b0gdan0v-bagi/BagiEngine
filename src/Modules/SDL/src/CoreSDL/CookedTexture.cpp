#include "CookedTexture.h"

#include <BECore/Math/NumberUtils.h>
#include <BECore/Renderer/MipChain.h>
#include <BECore/Utils/Sha256.h>
#include <basisu/transcoder/basisu_transcoder.h>

namespace BECore {

    namespace {

        /// The length that stands in front of every entry of the key-value data of KTX2, and the step the entries start at
        constexpr size_t kEntryLengthBytes = 4;
        constexpr size_t kEntryAlignment = 4;

        struct ValueRange {
            size_t offset = 0;
            size_t size = 0;
        };

        /// Where @p file holds the value of @p key, without the NUL that ends it; nothing for a file that is no KTX2 or has no such key. It reads
        /// the container itself: the transcoder must not see a file before its digest is checked
        Optional<ValueRange> FindKeyValue(Span<const uint8_t> file, StringView key) {
            if (file.size() < sizeof(basist::ktx2_header) || std::memcmp(file.data(), basist::g_ktx2_file_identifier, sizeof(basist::g_ktx2_file_identifier)) != 0) {
                return std::nullopt;
            }
            basist::ktx2_header header;
            std::memcpy(static_cast<void*>(&header), file.data(), sizeof(header));
            const uint64_t begin = static_cast<uint32_t>(header.m_kvd_byte_offset);
            const uint64_t end = begin + static_cast<uint32_t>(header.m_kvd_byte_length);
            if (end > file.size()) {
                return std::nullopt;
            }
            for (uint64_t at = begin; at + kEntryLengthBytes <= end;) {
                const uint32_t length = basisu::read_le_dword(file.data() + at);
                at += kEntryLengthBytes;
                if (length > end - at) {
                    return std::nullopt;
                }
                const StringView entry{reinterpret_cast<const char*>(file.data() + at), length};
                const size_t keyEnd = entry.find('\0');
                if (keyEnd == StringView::npos) {
                    return std::nullopt;
                }
                if (entry.substr(0, keyEnd) == key) {
                    size_t size = length - keyEnd - 1;
                    if (size > 0 && entry.back() == '\0') {
                        --size;
                    }
                    return ValueRange{static_cast<size_t>(at) + keyEnd + 1, size};
                }
                at += AlignUp(static_cast<uint64_t>(length), uint64_t{kEntryAlignment});
            }
            return std::nullopt;
        }

        String HexDigest(Span<const uint8_t> data) {
            constexpr StringView kDigits = "0123456789abcdef";
            const Sha256Digest digest = Sha256(data);
            String hex;
            hex.reserve(digest.size() * 2);
            for (const uint8_t byte : digest) {
                hex.push_back(kDigits[byte >> 4]);
                hex.push_back(kDigits[byte & 0x0F]);
            }
            return hex;
        }

        /// The digest of @p file with the characters of @p value, where the digest is kept, taken as zeros; the file gets them back
        String DigestAround(Span<uint8_t> file, ValueRange value) {
            Array<uint8_t, kCookedDigestLength> kept{};
            const Span<uint8_t> place = file.subspan(value.offset, value.size);
            std::copy(place.begin(), place.end(), kept.begin());
            std::fill(place.begin(), place.end(), static_cast<uint8_t>('0'));
            String digest = HexDigest({file.data(), file.size()});
            std::copy(kept.begin(), kept.end(), place.begin());
            return digest;
        }

        basist::transcoder_texture_format ToBasisFormat(TextureBlockFormat format) {
            switch (format) {
                case TextureBlockFormat::Astc4x4:
                    return basist::transcoder_texture_format::cTFASTC_LDR_4x4_RGBA;
                case TextureBlockFormat::Bc7:
                    return basist::transcoder_texture_format::cTFBC7_RGBA;
                case TextureBlockFormat::Etc2Rgba8:
                    return basist::transcoder_texture_format::cTFETC2_RGBA;
            }
            FATALERROR("Unknown block format");
            return basist::transcoder_texture_format::cTFRGBA32;
        }

        /// A transcoder ready to read @p file, or null. On the heap: it is too large for the stack of a pool thread
        UniquePtr<basist::ktx2_transcoder> StartTranscoder(Span<const uint8_t> file) {
            auto transcoder = MakeUnique<basist::ktx2_transcoder>();
            if (!transcoder->init(file.data(), static_cast<uint32_t>(file.size())) || !transcoder->start_transcoding()) {
                return nullptr;
            }
            return transcoder;
        }

        uint32_t LevelsToRead(uint32_t width, uint32_t height, uint32_t levelCount, TextureMips mips) {
            return std::min(MipChain::CountLevels(width, height, mips), levelCount);
        }

    }  // namespace

    void EnsureTranscoderInit() {
        // The transcoder's own guard is a plain flag, not safe between threads
        static const bool done = [] {
            basist::basisu_transcoder_init();
            return true;
        }();
        static_cast<void>(done);
    }

    String CookedTexturePath(StringView picturePath) {
        return Format("{}.ktx2", picturePath);
    }

    String CookedSourceKey(Span<const uint8_t> source, TextureMips mips) {
        return Format("cook {} mips {} size {} sha256 {}", kTextureCookVersion, mips.GetMaxLevels(), source.size(), HexDigest(source));
    }

    bool HasCookedSourceKey(Span<const uint8_t> file) {
        return FindKeyValue(file, kCookedSourceKeyName).has_value();
    }

    std::expected<void, String> SealCookedTexture(Span<uint8_t> file) {
        const auto value = FindKeyValue({file.data(), file.size()}, kCookedDigestKeyName);
        if (!value || value->size != kCookedDigestLength) {
            return std::unexpected(String("the file has no place for its digest"));
        }
        const String digest = DigestAround(file, *value);
        std::memcpy(file.data() + value->offset, digest.data(), digest.size());
        return {};
    }

    std::expected<CookedTexture, String> CookedTexture::Open(Vector<uint8_t> file) {
        const Span<uint8_t> bytes{file.data(), file.size()};
        const auto digest = FindKeyValue({file.data(), file.size()}, kCookedDigestKeyName);
        const auto sourceKey = FindKeyValue({file.data(), file.size()}, kCookedSourceKeyName);
        if (file.size() > std::numeric_limits<uint32_t>::max() || !digest || digest->size != kCookedDigestLength || !sourceKey) {
            return std::unexpected(String("not a cooked texture of the engine, or cut short"));
        }
        const StringView stored{reinterpret_cast<const char*>(file.data() + digest->offset), digest->size};
        const String expected = DigestAround(bytes, *digest);
        if (stored != StringView{expected}) {
            return std::unexpected(String("the cooked texture is damaged: its digest does not match"));
        }

        EnsureTranscoderInit();
        const auto transcoder = StartTranscoder({file.data(), file.size()});
        if (!transcoder || !transcoder->is_uastc() || transcoder->get_faces() != 1 || transcoder->get_layers() != 0) {
            return std::unexpected(String("the cooked texture is no 2D UASTC KTX2 file that the transcoder reads"));
        }

        CookedTexture texture;
        texture._sourceKey.assign(reinterpret_cast<const char*>(file.data() + sourceKey->offset), sourceKey->size);
        texture._width = transcoder->get_width();
        texture._height = transcoder->get_height();
        texture._levelCount = transcoder->get_levels();
        texture._hasAlpha = transcoder->get_has_alpha() != 0;
        texture._file = std::move(file);
        return texture;
    }

    std::expected<BlockImage, String> CookedTexture::ReadBlocks(TextureBlockFormat format, TextureMips mips) const {
        const auto transcoder = StartTranscoder({_file.data(), _file.size()});
        if (!transcoder) {
            return std::unexpected(String("the transcoder refuses the cooked texture"));
        }
        BlockImage image{format, _width, _height, LevelsToRead(_width, _height, _levelCount, mips), {}};
        image.blocks.resize(BlockImage::ChainBytes(_width, _height, image.levelCount));
        for (uint32_t level = 0; level < image.levelCount; ++level) {
            const size_t blockCount = BlockImage::LevelBytes(_width, _height, level) / BlockImage::kBlockBytes;
            if (!transcoder->transcode_image_level(level, 0, 0, image.blocks.data() + BlockImage::ChainBytes(_width, _height, level), static_cast<uint32_t>(blockCount), ToBasisFormat(format))) {
                return std::unexpected(Format("cannot transcode level {} of the cooked texture", level));
            }
        }
        return image;
    }

    std::expected<CookedRgba, String> CookedTexture::ReadRgba(TextureMips mips) const {
        const auto transcoder = StartTranscoder({_file.data(), _file.size()});
        if (!transcoder) {
            return std::unexpected(String("the transcoder refuses the cooked texture"));
        }
        CookedRgba result;
        result.image.width = _width;
        result.image.height = _height;
        result.image.hasAlpha = _hasAlpha;
        result.levelCount = LevelsToRead(_width, _height, _levelCount, mips);
        const auto baseBytes = static_cast<size_t>(MipChain::ChainBytes(_width, _height, 1));
        result.image.pixels.resize(baseBytes);
        result.mipPixels.resize(static_cast<size_t>(MipChain::ChainBytes(_width, _height, result.levelCount)) - baseBytes);
        for (uint32_t level = 0; level < result.levelCount; ++level) {
            uint8_t* destination = level == 0 ? result.image.pixels.data() : result.mipPixels.data() + static_cast<size_t>(MipChain::ChainBytes(_width, _height, level)) - baseBytes;
            const uint32_t pixelCount = MipChain::LevelSide(_width, level) * MipChain::LevelSide(_height, level);
            if (!transcoder->transcode_image_level(level, 0, 0, destination, pixelCount, basist::transcoder_texture_format::cTFRGBA32)) {
                return std::unexpected(Format("cannot transcode level {} of the cooked texture", level));
            }
        }
        return result;
    }

}  // namespace BECore
