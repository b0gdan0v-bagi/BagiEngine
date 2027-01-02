#include "SpriteImage.h"

#include <BECore/File/File.h>
#include <BECore/Utils/ScopeGuard.h>
#include <SDL3/SDL.h>
#include <SDL3_image/SDL_image.h>

namespace BECore {

    namespace {

        bool PixelCountMatches(const RgbaImage& image) {
            return image.pixels.size() == static_cast<size_t>(image.width) * image.height * kBytesPerPixel;
        }

        std::expected<Vector<uint8_t>, String> EncodePng(const RgbaImage& image) {
            if (image.width == 0 || image.height == 0 || !PixelCountMatches(image)) {
                return std::unexpected(Format("the {}x{} image has {} bytes of pixels", image.width, image.height, image.pixels.size()));
            }

            // SDL takes writable pixels; the encoder only reads them, so the image is not changed
            void* pixels = const_cast<uint8_t*>(image.pixels.data());
            SDL_Surface* surface = SDL_CreateSurfaceFrom(static_cast<int>(image.width), static_cast<int>(image.height), SDL_PIXELFORMAT_RGBA32, pixels, static_cast<int>(image.width * kBytesPerPixel));
            if (surface == nullptr) {
                return std::unexpected(Format("cannot make a surface for the image: {}", SDL_GetError()));
            }
            ScopeGuard surfaceGuard([surface]() { SDL_DestroySurface(surface); });

            SDL_IOStream* stream = SDL_IOFromDynamicMem();
            if (stream == nullptr) {
                return std::unexpected(Format("cannot open a memory stream: {}", SDL_GetError()));
            }
            ScopeGuard streamGuard([stream]() { SDL_CloseIO(stream); });
            // closeio is false: the bytes belong to the stream and are gone when it is closed
            if (!IMG_SavePNG_IO(surface, stream, false)) {
                return std::unexpected(Format("cannot encode the PNG: {}", SDL_GetError()));
            }
            const Sint64 size = SDL_GetIOSize(stream);
            const auto* memory = static_cast<const uint8_t*>(SDL_GetPointerProperty(SDL_GetIOProperties(stream), SDL_PROP_IOSTREAM_DYNAMIC_MEMORY_POINTER, nullptr));
            if (size <= 0 || memory == nullptr) {
                return std::unexpected(String("the PNG encoder produced no bytes"));
            }
            return Vector<uint8_t>(memory, memory + size);
        }

    }  // namespace

    std::expected<RgbaImage, String> LoadRgbaImage(const Path& file) {
        return ReadImageFile(file, kMaxSpriteImageSide);
    }

    std::expected<void, String> SaveRgbaPng(const Path& file, const RgbaImage& image) {
        const auto png = EncodePng(image);
        if (!png) {
            return std::unexpected(png.error());
        }
        auto out = File::Open(file.View(), FileMode::Write);
        if (!out) {
            return std::unexpected(Format("cannot write the PNG: {}", out.error()));
        }
        auto written = out->Write(png->data(), png->size());
        if (written) {
            written = out->Close();
        }
        if (!written) {
            return std::unexpected(Format("cannot write the PNG '{}': {}", file.View(), written.error()));
        }
        return {};
    }

    std::expected<void, String> ReplaceRgbaPng(const Path& file, const RgbaImage& image) {
        const auto png = EncodePng(image);
        if (!png) {
            return std::unexpected(png.error());
        }
        // WriteFileAtomically would make the folder
        if (const Path folder = file.Parent(); !folder.Empty() && !IsDirectory(folder.View())) {
            return std::unexpected(Format("cannot replace the PNG: there is no folder '{}'", folder.View()));
        }
        if (const auto written = WriteFileAtomically(file.View(), Span<const uint8_t>{png->data(), png->size()}, WriteDurability::Flushed); !written) {
            return std::unexpected(Format("cannot replace the PNG: {}", written.error()));
        }
        return {};
    }

}  // namespace BECore
