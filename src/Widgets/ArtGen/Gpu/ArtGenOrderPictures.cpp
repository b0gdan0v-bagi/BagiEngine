#include "ArtGenOrderPictures.h"

#include <CoreSDL/ImageFile.h>
#include <Widgets/ArtGen/Gpu/ArtGenOrderPng.h>

namespace BECore {

    namespace {

        /// A box filter over 2x2 blocks of RGBA pixels; an odd last column or row is counted twice
        PixelBuffer Halved(const PixelBuffer& image) {
            PixelBuffer half;
            half.width = (image.width + 1) / 2;
            half.height = (image.height + 1) / 2;
            half.rgba.reserve(static_cast<size_t>(half.width) * half.height * kBytesPerPixel);
            const auto at = [&image](uint32_t x, uint32_t y, size_t channel) {
                const size_t pixel = static_cast<size_t>(std::min(y, image.height - 1)) * image.width + std::min(x, image.width - 1);
                return static_cast<uint32_t>(image.rgba[pixel * kBytesPerPixel + channel]);
            };
            for (uint32_t y = 0; y < image.height; y += 2) {
                for (uint32_t x = 0; x < image.width; x += 2) {
                    for (size_t channel = 0; channel < kBytesPerPixel; ++channel) {
                        half.rgba.push_back(static_cast<uint8_t>((at(x, y, channel) + at(x + 1, y, channel) + at(x, y + 1, channel) + at(x + 1, y + 1, channel) + 2) / 4));
                    }
                }
            }
            return half;
        }

        /// The PNG of @p image with no more channels than it needs
        Vector<uint8_t> Encoded(const PixelBuffer& image) {
            bool opaque = true;
            bool grey = true;
            for (size_t i = 0; i < image.rgba.size(); i += kBytesPerPixel) {
                opaque = opaque && image.rgba[i + 3] == 255;
                grey = grey && image.rgba[i] == image.rgba[i + 1] && image.rgba[i] == image.rgba[i + 2];
            }
            if (!opaque) {
                return EncodeArtGenOrderPng(image.width, image.height, kBytesPerPixel, image.rgba);
            }
            const uint32_t channels = grey ? 1 : 3;
            Vector<uint8_t> pixels;
            pixels.reserve(static_cast<size_t>(image.width) * image.height * channels);
            for (size_t i = 0; i < image.rgba.size(); i += kBytesPerPixel) {
                pixels.insert(pixels.end(), image.rgba.begin() + i, image.rgba.begin() + i + channels);
            }
            return EncodeArtGenOrderPng(image.width, image.height, channels, pixels);
        }

    }  // namespace

    std::expected<bool, String> HalveLargestArtGenOrderPicture(Vector<ArtGenOrderPicture>& pictures) {
        ArtGenOrderPicture* largest = nullptr;
        for (ArtGenOrderPicture& picture : pictures) {
            if (std::max(picture.width, picture.height) > kMinArtGenOrderShrunkSide && (largest == nullptr || picture.bytes.size() > largest->bytes.size())) {
                largest = &picture;
            }
        }
        if (largest == nullptr) {
            return false;
        }
        const auto image = DecodePngOrJpegImage(largest->bytes, std::max(largest->width, largest->height));
        if (!image) {
            return std::unexpected(Format("the order is too long and the picture '{}' cannot be read to make it smaller: {}", largest->path, image.error()));
        }
        const PixelBuffer half = Halved(*image);
        Vector<uint8_t> bytes = Encoded(half);
        LOG_INFO("ArtGen GPU: '{}' of an order is halved to {}x{}, {} bytes from {}", largest->path, half.width, half.height, bytes.size(), largest->bytes.size());
        largest->bytes = std::move(bytes);
        largest->width = half.width;
        largest->height = half.height;
        return true;
    }

    String DescribeArtGenOrderPictures(const Vector<ArtGenOrderPicture>& pictures) {
        if (pictures.empty()) {
            return String("it has none");
        }
        String text;
        for (const ArtGenOrderPicture& picture : pictures) {
            if (!text.empty()) {
                text.append("; ");
            }
            text.append(Format("{} {}x{} {} bytes", picture.path, picture.width, picture.height, picture.bytes.size()));
        }
        return text;
    }

}  // namespace BECore
