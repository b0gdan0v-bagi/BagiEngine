#include "ImageFile.h"

#include <BECore/Profiler/Alloc/AllocRouting.h>
#include <BECore/Renderer/JpegSides.h>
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

        // The BMP layout: a file header, then an info header that starts with its own size, which also tells how wide the two sides are
        constexpr size_t kBmpInfoAt = 14;
        constexpr size_t kBmpWidthAt = kBmpInfoAt + sizeof(uint32_t);
        constexpr uint32_t kBmpCoreHeaderBytes = 12;
        constexpr uint32_t kBmpInfoHeaderBytes = 40;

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

        bool IsBmp(Span<const uint8_t> bytes) {
            return bytes.size() >= 2 && bytes[0] == 'B' && bytes[1] == 'M';
        }

        /// The little-endian number of type T at @p at; the caller has checked that it lies in @p bytes
        template <typename T>
        T ReadLittleEndian(Span<const uint8_t> bytes, size_t at) {
            uint32_t value = 0;
            for (size_t i = 0; i < sizeof(T); ++i) {
                value |= static_cast<uint32_t>(bytes[at + i]) << (8 * i);
            }
            return static_cast<T>(value);
        }

        /// Refuses a BMP by the sides of its header, read as SDL_LoadBMP_IO reads them
        std::expected<void, String> CheckBmpSides(Span<const uint8_t> bytes, uint32_t maxSide) {
            const auto cut = []() { return std::unexpected(String("cannot read the BMP: its header is cut")); };
            if (bytes.size() < kBmpWidthAt) {
                return cut();
            }
            const uint32_t headerBytes = ReadLittleEndian<uint32_t>(bytes, kBmpInfoAt);
            if (headerBytes == kBmpCoreHeaderBytes) {
                if (bytes.size() < kBmpWidthAt + 2 * sizeof(uint16_t)) {
                    return cut();
                }
                return CheckSides(ReadLittleEndian<uint16_t>(bytes, kBmpWidthAt), ReadLittleEndian<uint16_t>(bytes, kBmpWidthAt + sizeof(uint16_t)), maxSide);
            }
            if (headerBytes < kBmpInfoHeaderBytes) {
                return std::unexpected(Format("cannot read the BMP: a header of {} bytes is unknown", headerBytes));
            }
            if (bytes.size() < kBmpWidthAt + 2 * sizeof(int32_t)) {
                return cut();
            }
            const int32_t width = ReadLittleEndian<int32_t>(bytes, kBmpWidthAt);
            const int32_t height = ReadLittleEndian<int32_t>(bytes, kBmpWidthAt + sizeof(int32_t));
            // A negative height is a top-down picture; the lowest int has no positive counterpart
            if (height == std::numeric_limits<int32_t>::min()) {
                return std::unexpected(String("cannot read the BMP: its height is out of range"));
            }
            return CheckSides(width, height < 0 ? -height : height, maxSide);
        }

        /// The largest block stb may ask for while it decodes a PNG of @p size bytes with these sides: twice, for the buffers it grows by doubling
        size_t StbBlockLimit(int width, int height, size_t size) {
            const size_t rawBytes = static_cast<size_t>(height) * (static_cast<size_t>(width) * kMaxRawPixelBytes + 1);
            return 2 * std::max(rawBytes, size) + kStbSlackBytes;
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

            gStbBlockLimit = StbBlockLimit(width, height, size);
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

        std::expected<RgbaImage, String> DecodeBmp(Span<const uint8_t> bytes, uint32_t maxSide) {
            // Before the decoder, which allocates by these sides
            if (auto sides = CheckBmpSides(bytes, maxSide); !sides) {
                return std::unexpected(std::move(sides.error()));
            }

            SDL_IOStream* stream = SDL_IOFromConstMem(bytes.data(), bytes.size());
            if (stream == nullptr) {
                return std::unexpected(Format("cannot read the BMP: {}", SDL_GetError()));
            }
            ScopeGuard streamGuard([stream]() { SDL_CloseIO(stream); });
            SDL_Surface* loaded = IMG_LoadBMP_IO(stream);
            if (loaded == nullptr) {
                return std::unexpected(Format("cannot decode the BMP: {}", SDL_GetError()));
            }
            ScopeGuard loadedGuard([loaded]() { SDL_DestroySurface(loaded); });
            return ConvertToRgba(loaded, maxSide);
        }

    }  // namespace

    bool IsImageFileExtension(StringView extension) {
        constexpr Array<StringView, 4> kExtensions = {".bmp", ".png", ".jpg", ".jpeg"};
        return std::find(kExtensions.begin(), kExtensions.end(), extension) != kExtensions.end();
    }

    std::expected<RgbaImage, String> ReadImageFile(const Path& file, uint32_t maxSide) {
        const char* path = file.CStr();

        size_t size = 0;
        void* bytes = SDL_LoadFile(path, &size);
        if (bytes == nullptr) {
            return std::unexpected(Format("cannot read the image: {}", SDL_GetError()));
        }
        ScopeGuard bytesGuard([bytes]() { SDL_free(bytes); });

        const Span<const uint8_t> content(static_cast<const uint8_t*>(bytes), size);
        if (IsPng(content.data(), content.size())) {
            return DecodePng(content.data(), content.size(), maxSide);
        }
        if (IsJpeg(content)) {
            return DecodeJpeg(content, maxSide);
        }
        if (IsBmp(content)) {
            return DecodeBmp(content, maxSide);
        }
        return std::unexpected(String("cannot read the image: it is neither PNG, JPEG nor BMP"));
    }

    std::expected<RgbaImage, String> DecodePngImage(Span<const uint8_t> bytes, uint32_t maxSide) {
        if (!IsPng(bytes.data(), bytes.size())) {
            return std::unexpected(String("the data is no PNG"));
        }
        return DecodePng(bytes.data(), bytes.size(), maxSide);
    }

    std::expected<Gray16Image, String> DecodeGray16Png(Span<const uint8_t> bytes, uint32_t maxSide) {
        if (!IsPng(bytes.data(), bytes.size())) {
            return std::unexpected(String("the data is no PNG"));
        }
        if (bytes.size() > static_cast<size_t>(INT_MAX)) {
            return std::unexpected(String("the PNG file is too large"));
        }
        const int length = static_cast<int>(bytes.size());
        int width = 0;
        int height = 0;
        int channels = 0;
        if (stbi_info_from_memory(bytes.data(), length, &width, &height, &channels) == 0) {
            return std::unexpected(Format("cannot read the PNG: {}", stbi_failure_reason()));
        }
        if (auto sides = CheckSides(width, height, maxSide); !sides) {
            return std::unexpected(std::move(sides.error()));
        }
        if (channels != 1) {
            return std::unexpected(String(channels == kGreyAlphaChannels ? "the picture has an alpha channel, not grayscale alone" : "the picture is in colour, not grayscale"));
        }
        if (stbi_is_16_bit_from_memory(bytes.data(), length) == 0) {
            return std::unexpected(String("the picture has 8 bits or fewer a pixel, not 16"));
        }

        gStbBlockLimit = StbBlockLimit(width, height, bytes.size());
        ScopeGuard limitGuard([]() { gStbBlockLimit = std::numeric_limits<size_t>::max(); });

        stbi_us* decoded = stbi_load_16_from_memory(bytes.data(), length, &width, &height, &channels, 1);
        if (decoded == nullptr) {
            return std::unexpected(Format("cannot decode the PNG: {}", stbi_failure_reason()));
        }
        ScopeGuard decodedGuard([decoded]() { stbi_image_free(decoded); });

        Gray16Image image;
        image.width = static_cast<uint32_t>(width);
        image.height = static_cast<uint32_t>(height);
        image.samples.assign(decoded, decoded + static_cast<size_t>(image.width) * image.height);
        return image;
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
