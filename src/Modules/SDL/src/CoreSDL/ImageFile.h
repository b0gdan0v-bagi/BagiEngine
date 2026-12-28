#pragma once

#include <BECore/File/Path.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>
#include <limits>

namespace BECore {

    /// Bytes of one pixel of an RgbaImage: R, G, B, A
    inline constexpr size_t kBytesPerPixel = 4;

    /// The `maxSide` of ReadImageFile when the caller names none
    inline constexpr uint32_t kMaxImageFileSide = 16384;

    /// The `maxSide` of ReadImageFile that refuses no size
    inline constexpr uint32_t kNoImageSideLimit = std::numeric_limits<uint32_t>::max();

    /// Pixels on the CPU: row-major, `kBytesPerPixel` bytes per pixel, straight alpha, no row padding, so `pixels.size() == width * height * kBytesPerPixel`
    struct RgbaImage {
        uint32_t width = 0;
        uint32_t height = 0;
        Vector<uint8_t> pixels;
        bool hasAlpha = true;  // false: the file has no alpha channel, so every pixel is opaque
    };

    /// The samples of a grayscale picture of 16 bits, row by row from the top, so `samples.size() == width * height`
    struct Gray16Image {
        uint32_t width = 0;
        uint32_t height = 0;
        Vector<uint16_t> samples;
    };

    /// Whether @p extension (with its dot, lower case, as IResourceLoader::CanLoad gets it) is a file type the texture loaders read: `.bmp .png .jpg .jpeg`
    [[nodiscard]] bool IsImageFileExtension(StringView extension);

    /**
     * @brief Reads a PNG, JPEG or BMP file as straight RGBA; the content, not the name, says which.
     *
     * Another format is refused: its sides cannot be read before a decoder allocates by them. A side above @p maxSide is refused before the pixels
     * are allocated, and so is a JPEG that does not reach its end marker. A PNG keeps the exact colour of a partly transparent pixel on every
     * platform. The error is a line for a log or a status text.
     */
    [[nodiscard]] std::expected<RgbaImage, String> ReadImageFile(const Path& file, uint32_t maxSide = kMaxImageFileSide);

    /**
     * @brief Decodes a PNG held in memory as straight RGBA; @p bytes may be a peer's.
     *
     * Another format is refused. A side above @p maxSide is refused before the pixels are allocated, and so is data that inflates far past what the
     * sides of the header can hold. The error is a line for a log or a status text.
     */
    [[nodiscard]] std::expected<RgbaImage, String> DecodePngImage(Span<const uint8_t> bytes, uint32_t maxSide);

    /**
     * @brief Decodes a grayscale PNG of 16 bits held in memory, every value as the file has it
     *
     * A PNG of another depth, one with colour or alpha and another format are refused. A side above @p maxSide is refused before the samples are
     * allocated. The error is a line for a log or a status text.
     */
    [[nodiscard]] std::expected<Gray16Image, String> DecodeGray16Png(Span<const uint8_t> bytes, uint32_t maxSide);

    /**
     * @brief Decodes a PNG or JPEG of a content file held in memory as straight RGBA: IRenderer::DecodeImage() of the GPU backends.
     *
     * A PNG as by DecodePngImage(). A side above @p maxSide is refused before the pixels are allocated; a JPEG that does not reach its end marker
     * is refused too. The error is a line for a log or a status text.
     */
    [[nodiscard]] std::expected<PixelBuffer, String> DecodePngOrJpegImage(Span<const uint8_t> bytes, uint32_t maxSide);

}  // namespace BECore
