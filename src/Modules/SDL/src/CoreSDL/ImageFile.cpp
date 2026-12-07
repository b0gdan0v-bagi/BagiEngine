#include "ImageFile.h"

#include <BECore/Profiler/Alloc/AllocRouting.h>
#include <BECore/Utils/ScopeGuard.h>
#include <SDL3/SDL.h>
#include <SDL3_image/SDL_image.h>
#include <climits>

namespace {

    /// The largest block stb_image may ask for on this thread. Its allocator takes no context, and its inflate otherwise grows a buffer up to
    /// gigabytes for a small file that lies about its size
    thread_local size_t gStbBlockLimit = std::numeric_limits<size_t>::max();

    void* StbMalloc(size_t size) {
        return size <= gStbBlockLimit ? BECore::AllocRouting::Malloc(BECore::AllocSource::Stb, size) : nullptr;
    }

    void* StbRealloc(void* block, size_t size) {
        return size <= gStbBlockLimit ? BECore::AllocRouting::Realloc(BECore::AllocSource::Stb, block, size) : nullptr;
    }

}  // namespace

// The one translation unit that holds stb_image (src/Modules/stb/README.md). Every function is static, so the copy inside SDL_image links beside it
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_FAILURE_USERMSG
#define STBI_MALLOC(size) ::StbMalloc(size)
#define STBI_REALLOC(ptr, size) ::StbRealloc((ptr), (size))
#define STBI_FREE(ptr) ::BECore::AllocRouting::Free(::BECore::AllocSource::Stb, (ptr))
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Weverything"
#elif defined(_MSC_VER)
#pragma warning(push, 0)
#endif
#include <stb_image.h>
#if defined(__clang__)
#pragma clang diagnostic pop
#elif defined(_MSC_VER)
#pragma warning(pop)
#endif

namespace BECore {

    namespace {

        constexpr Array<uint8_t, 8> kPngSignature = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
        constexpr int kGreyAlphaChannels = 2;
        constexpr int kRgbaChannels = 4;
        /// Of a decoded pixel before it is cut to RGBA8: four channels of 16 bits
        constexpr size_t kMaxRawPixelBytes = 8;
        /// What a small image may need beyond its pixels: an interlaced one has more rows, and the compressed data is gathered in blocks
        constexpr size_t kStbSlackBytes = 64 * 1024;

        std::expected<void, String> CheckSides(int width, int height, uint32_t maxSide) {
            if (width <= 0 || height <= 0) {
                return std::unexpected(String("the image is empty"));
            }
            if (static_cast<uint32_t>(width) > maxSide || static_cast<uint32_t>(height) > maxSide) {
                return std::unexpected(Format("the {}x{} image is over {} pixels on a side", width, height, maxSide));
            }
            return {};
        }

        bool IsPng(const uint8_t* bytes, size_t size) {
            return size >= kPngSignature.size() && std::equal(kPngSignature.begin(), kPngSignature.end(), bytes);
        }

        constexpr Array<uint8_t, 2> kJpegSignature = {0xFF, 0xD8};
        constexpr uint8_t kJpegMarker = 0xFF;
        constexpr uint8_t kJpegStuffedByte = 0x00;
        constexpr uint8_t kJpegFirstRestart = 0xD0;
        constexpr uint8_t kJpegLastRestart = 0xD7;
        constexpr uint8_t kJpegEndOfImage = 0xD9;
        constexpr uint8_t kJpegStartOfScan = 0xDA;
        /// The markers of a frame header are this range without the three below
        constexpr uint8_t kJpegFirstFrame = 0xC0;
        constexpr uint8_t kJpegLastFrame = 0xCF;
        constexpr uint8_t kJpegHuffmanTables = 0xC4;
        constexpr uint8_t kJpegReserved = 0xC8;
        constexpr uint8_t kJpegArithmeticConditioning = 0xCC;
        /// A segment starts with its length, which counts these bytes too
        constexpr size_t kJpegLengthBytes = 2;
        /// Of a frame header, from its length: the length, the precision, the height, the width
        constexpr size_t kJpegHeightAt = 3;
        constexpr size_t kJpegWidthAt = 5;
        constexpr size_t kJpegFrameBytes = 7;

        struct JpegSides {
            int width = 0;
            int height = 0;
        };

        bool IsJpeg(Span<const uint8_t> bytes) {
            return bytes.size() >= kJpegSignature.size() && std::equal(kJpegSignature.begin(), kJpegSignature.end(), bytes.data());
        }

        bool IsJpegFrameHeader(uint8_t marker) {
            return marker >= kJpegFirstFrame && marker <= kJpegLastFrame && marker != kJpegHuffmanTables && marker != kJpegReserved && marker != kJpegArithmeticConditioning;
        }

        int ReadBigEndian16(Span<const uint8_t> bytes, size_t at) {
            return (bytes[at] << 8) | bytes[at + 1];
        }

        /// Where the marker after the compressed data of a scan starts: inside the data a marker byte is followed by a zero or a restart number
        size_t SkipJpegScan(Span<const uint8_t> bytes, size_t at) {
            for (; at + 1 < bytes.size(); ++at) {
                const uint8_t next = bytes[at + 1];
                if (bytes[at] == kJpegMarker && next != kJpegStuffedByte && next != kJpegMarker && (next < kJpegFirstRestart || next > kJpegLastRestart)) {
                    return at;
                }
            }
            return bytes.size();
        }

        /// The sides in the frame header of a JPEG. The segments are walked up to the end marker, because the decoder fills what a cut file lacks
        /// and reports success
        std::expected<JpegSides, String> ReadJpegSides(Span<const uint8_t> bytes) {
            Optional<JpegSides> sides;
            size_t at = kJpegSignature.size();
            while (at < bytes.size() && bytes[at] == kJpegMarker) {
                while (at < bytes.size() && bytes[at] == kJpegMarker) {
                    ++at;
                }
                if (at == bytes.size()) {
                    break;
                }
                const uint8_t marker = bytes[at++];
                if (marker == kJpegEndOfImage) {
                    if (!sides) {
                        break;
                    }
                    return *sides;
                }
                if (bytes.size() - at < kJpegLengthBytes) {
                    break;
                }
                const auto length = static_cast<size_t>(ReadBigEndian16(bytes, at));
                if (length < kJpegLengthBytes || length > bytes.size() - at) {
                    break;
                }
                if (IsJpegFrameHeader(marker)) {
                    // A second frame header could name other sides than the checked ones
                    if (sides || length < kJpegFrameBytes) {
                        break;
                    }
                    sides = JpegSides{.width = ReadBigEndian16(bytes, at + kJpegWidthAt), .height = ReadBigEndian16(bytes, at + kJpegHeightAt)};
                }
                at += length;
                if (marker == kJpegStartOfScan) {
                    at = SkipJpegScan(bytes, at);
                }
            }
            return std::unexpected(String("the JPEG is cut short or damaged"));
        }

        // SDL_image on Apple decodes a PNG through ImageIO, which premultiplies the colour by the alpha and never reverses it, so the colour of every
        // partly transparent pixel would differ from the file and from the other platforms. stb_image gives the file's own bytes everywhere
        std::expected<RgbaImage, String> DecodePng(const uint8_t* bytes, size_t size, uint32_t maxSide) {
            if (size > static_cast<size_t>(INT_MAX)) {
                return std::unexpected(String("the PNG file is too large"));
            }
            const int length = static_cast<int>(size);
            int width = 0;
            int height = 0;
            int channels = 0;
            if (stbi_info_from_memory(bytes, length, &width, &height, &channels) == 0) {
                return std::unexpected(Format("cannot read the PNG: {}", stbi_failure_reason()));
            }
            if (auto sides = CheckSides(width, height, maxSide); !sides) {
                return std::unexpected(std::move(sides.error()));
            }

            // Twice, for the buffers stb grows by doubling
            const size_t rawBytes = static_cast<size_t>(height) * (static_cast<size_t>(width) * kMaxRawPixelBytes + 1);
            gStbBlockLimit = 2 * std::max(rawBytes, size) + kStbSlackBytes;
            ScopeGuard limitGuard([]() { gStbBlockLimit = std::numeric_limits<size_t>::max(); });

            int decodedChannels = 0;
            stbi_uc* decoded = stbi_load_from_memory(bytes, length, &width, &height, &decodedChannels, static_cast<int>(kBytesPerPixel));
            if (decoded == nullptr) {
                return std::unexpected(Format("cannot decode the PNG: {}", stbi_failure_reason()));
            }
            ScopeGuard decodedGuard([decoded]() { stbi_image_free(decoded); });

            RgbaImage image;
            image.width = static_cast<uint32_t>(width);
            image.height = static_cast<uint32_t>(height);
            image.hasAlpha = channels == kGreyAlphaChannels || channels == kRgbaChannels;
            image.pixels.assign(decoded, decoded + static_cast<size_t>(image.width) * image.height * kBytesPerPixel);
            return image;
        }

        std::expected<RgbaImage, String> ConvertToRgba(SDL_Surface* loaded, uint32_t maxSide) {
            if (auto sides = CheckSides(loaded->w, loaded->h, maxSide); !sides) {
                return std::unexpected(std::move(sides.error()));
            }

            bool hasAlpha = SDL_ISPIXELFORMAT_ALPHA(loaded->format) || SDL_SurfaceHasColorKey(loaded);
            if (const SDL_Palette* palette = SDL_GetSurfacePalette(loaded); palette != nullptr) {
                for (int i = 0; i < palette->ncolors; ++i) {
                    hasAlpha = hasAlpha || palette->colors[i].a != SDL_ALPHA_OPAQUE;
                }
            }

            SDL_Surface* converted = SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGBA32);
            if (converted == nullptr) {
                return std::unexpected(Format("cannot convert the image to RGBA: {}", SDL_GetError()));
            }
            ScopeGuard convertedGuard([converted]() { SDL_DestroySurface(converted); });

            RgbaImage image;
            image.width = static_cast<uint32_t>(converted->w);
            image.height = static_cast<uint32_t>(converted->h);
            image.hasAlpha = hasAlpha;
            const size_t rowBytes = static_cast<size_t>(image.width) * kBytesPerPixel;
            image.pixels.resize(rowBytes * image.height);
            const auto* source = static_cast<const uint8_t*>(converted->pixels);
            // The surface rows are `pitch` bytes apart, which can be more than the width needs
            for (uint32_t row = 0; row < image.height; ++row) {
                std::copy_n(source + static_cast<size_t>(row) * static_cast<size_t>(converted->pitch), rowBytes, image.pixels.data() + static_cast<size_t>(row) * rowBytes);
            }
            return image;
        }

        std::expected<RgbaImage, String> DecodeThroughSdlImage(const char* utf8Path, uint32_t maxSide) {
            SDL_Surface* loaded = IMG_Load(utf8Path);
            if (loaded == nullptr) {
                return std::unexpected(Format("cannot read the image: {}", SDL_GetError()));
            }
            ScopeGuard loadedGuard([loaded]() { SDL_DestroySurface(loaded); });
            return ConvertToRgba(loaded, maxSide);
        }

        std::expected<RgbaImage, String> DecodeJpeg(Span<const uint8_t> bytes, uint32_t maxSide) {
            const auto header = ReadJpegSides(bytes);
            if (!header) {
                return std::unexpected(header.error());
            }
            // Before the decoder, which allocates by these sides
            if (auto sides = CheckSides(header->width, header->height, maxSide); !sides) {
                return std::unexpected(std::move(sides.error()));
            }

            SDL_IOStream* stream = SDL_IOFromConstMem(bytes.data(), bytes.size());
            if (stream == nullptr) {
                return std::unexpected(Format("cannot read the JPEG: {}", SDL_GetError()));
            }
            ScopeGuard streamGuard([stream]() { SDL_CloseIO(stream); });
            SDL_Surface* loaded = IMG_LoadJPG_IO(stream);
            if (loaded == nullptr) {
                return std::unexpected(Format("cannot decode the JPEG: {}", SDL_GetError()));
            }
            ScopeGuard loadedGuard([loaded]() { SDL_DestroySurface(loaded); });
            return ConvertToRgba(loaded, maxSide);
        }

    }  // namespace

    std::expected<RgbaImage, String> ReadImageFile(const Path& file, uint32_t maxSide) {
        const char* path = file.CStr();

        size_t size = 0;
        void* bytes = SDL_LoadFile(path, &size);
        if (bytes == nullptr) {
            return std::unexpected(Format("cannot read the image: {}", SDL_GetError()));
        }
        ScopeGuard bytesGuard([bytes]() { SDL_free(bytes); });

        const auto* data = static_cast<const uint8_t*>(bytes);
        return IsPng(data, size) ? DecodePng(data, size, maxSide) : DecodeThroughSdlImage(path, maxSide);
    }

    std::expected<RgbaImage, String> DecodePngImage(Span<const uint8_t> bytes, uint32_t maxSide) {
        if (!IsPng(bytes.data(), bytes.size())) {
            return std::unexpected(String("the data is no PNG"));
        }
        return DecodePng(bytes.data(), bytes.size(), maxSide);
    }

    std::expected<PixelBuffer, String> DecodePngOrJpegImage(Span<const uint8_t> bytes, uint32_t maxSide) {
        std::expected<RgbaImage, String> image = std::unexpected(String("the data is neither PNG nor JPEG"));
        if (IsPng(bytes.data(), bytes.size())) {
            image = DecodePng(bytes.data(), bytes.size(), maxSide);
        } else if (IsJpeg(bytes)) {
            image = DecodeJpeg(bytes, maxSide);
        }
        if (!image) {
            return std::unexpected(std::move(image.error()));
        }
        return PixelBuffer{image->width, image->height, std::move(image->pixels)};
    }

}  // namespace BECore
