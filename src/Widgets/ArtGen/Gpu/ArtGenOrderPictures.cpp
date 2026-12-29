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

        /// The PNG of @p image with no more channels than it needs, none when it is given up as longer than @p maxBytes
        Optional<Vector<uint8_t>> Encoded(const PixelBuffer& image, size_t maxBytes) {
            bool opaque = true;
            bool grey = true;
            for (size_t i = 0; i < image.rgba.size(); i += kBytesPerPixel) {
                opaque = opaque && image.rgba[i + 3] == 255;
                grey = grey && image.rgba[i] == image.rgba[i + 1] && image.rgba[i] == image.rgba[i + 2];
            }
            if (!opaque) {
                return EncodeArtGenOrderPngWithin(image.width, image.height, kBytesPerPixel, image.rgba, maxBytes);
            }
            const uint32_t channels = grey ? 1 : 3;
            Vector<uint8_t> pixels;
            pixels.reserve(static_cast<size_t>(image.width) * image.height * channels);
            for (size_t i = 0; i < image.rgba.size(); i += kBytesPerPixel) {
                pixels.insert(pixels.end(), image.rgba.begin() + i, image.rgba.begin() + i + channels);
            }
            return EncodeArtGenOrderPngWithin(image.width, image.height, channels, pixels, maxBytes);
        }

        /// The PNG of @p picture halved `picture.halvings` times, decoded and halved from where the last call left it
        std::expected<Optional<Vector<uint8_t>>, String> EncodeHalving(ArtGenOrderPicture& picture, size_t maxBytes, ArtGenOrderPictureCache* cache) {
            if (picture.decoded.rgba.empty()) {
                auto image = DecodePngOrJpegImage(picture.original, kMaxArtGenOrderPictureSide);
                if (!image) {
                    return std::unexpected(Format("the order is too long and the picture '{}' cannot be read to make it smaller: {}", picture.path, image.error()));
                }
                picture.decoded = std::move(*image);
                picture.decodedHalvings = 0;
                if (cache != nullptr) {
                    cache->CountDecode();
                }
            }
            for (; picture.decodedHalvings < picture.halvings; ++picture.decodedHalvings) {
                picture.decoded = Halved(picture.decoded);
            }
            Optional<Vector<uint8_t>> bytes = Encoded(picture.decoded, maxBytes);
            if (bytes && cache != nullptr) {
                cache->CountEncode();
            }
            return bytes;
        }

    }  // namespace

    ArtGenOrderCachedPicture* ArtGenOrderPictureCache::Find(const ArtGenOrderPictureFile& file) {
        const auto found = std::find_if(_pictures.begin(), _pictures.end(), [&file](const ArtGenOrderCachedPicture& picture) {
            return picture.file.real == file.real && picture.file.modifyTimeNs == file.modifyTimeNs && picture.file.size == file.size;
        });
        return found == _pictures.end() ? nullptr : &*found;
    }

    void ArtGenOrderPictureCache::Add(const ArtGenOrderPictureFile& file, uint32_t width, uint32_t height) {
        const auto same = std::find_if(_pictures.begin(), _pictures.end(), [&file](const ArtGenOrderCachedPicture& picture) { return picture.file.real == file.real; });
        if (same != _pictures.end()) {
            _pictures.erase(same);
        } else if (_pictures.size() >= kMaxArtGenOrderCachedPictures) {
            _pictures.erase(_pictures.begin());
        }
        _pictures.push_back({file, width, height, {}});
    }

    std::expected<bool, String> HalveLargestArtGenOrderPicture(Vector<ArtGenOrderPicture>& pictures, size_t maxBytes, ArtGenOrderPictureCache* cache) {
        // A given up PNG is longer than the budget, which no finished one that is worth halving before it is
        const auto length = [](const ArtGenOrderPicture& picture) { return picture.givenUp ? SIZE_MAX : picture.bytes.size(); };
        ArtGenOrderPicture* largest = nullptr;
        for (ArtGenOrderPicture& picture : pictures) {
            if (std::max(picture.width, picture.height) > kMinArtGenOrderShrunkSide && (largest == nullptr || length(picture) > length(*largest))) {
                largest = &picture;
            }
        }
        if (largest == nullptr) {
            return false;
        }
        if (largest->halvings == 0) {
            largest->original = std::move(largest->bytes);
        }
        ++largest->halvings;
        largest->width = (largest->width + 1) / 2;
        largest->height = (largest->height + 1) / 2;
        // A picture that cannot be halved again is always written, so that a refusal lists real lengths
        const size_t within = std::max(largest->width, largest->height) > kMinArtGenOrderShrunkSide ? maxBytes : kNoArtGenOrderBudget;

        ArtGenOrderHalving* kept = nullptr;
        if (ArtGenOrderCachedPicture* cached = cache != nullptr && !largest->file.real.empty() ? cache->Find(largest->file) : nullptr) {
            if (cached->halvings.size() < largest->halvings) {
                cached->halvings.resize(largest->halvings);
            }
            kept = &cached->halvings[largest->halvings - 1];
        }
        Optional<Vector<uint8_t>> bytes;
        if (kept != nullptr && !kept->bytes.empty()) {
            bytes = kept->bytes;
        } else if (kept == nullptr || kept->longerThan < within) {
            auto encoded = EncodeHalving(*largest, within, cache);
            if (!encoded) {
                return std::unexpected(std::move(encoded.error()));
            }
            bytes = std::move(*encoded);
            if (kept != nullptr) {
                if (bytes) {
                    kept->bytes = *bytes;
                } else {
                    kept->longerThan = within;
                }
            }
        }
        largest->givenUp = !bytes;
        if (bytes) {
            LOG_INFO("ArtGen GPU: '{}' of an order is halved to {}x{}, {} bytes", largest->path, largest->width, largest->height, bytes->size());
            largest->bytes = std::move(*bytes);
        } else {
            largest->bytes.clear();
        }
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
